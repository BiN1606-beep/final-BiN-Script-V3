/*
    this time i know what im doing, trust
*/

//#include <algorithm>
//#include <cstddef>
//#include <cstdlib>
//#include <cctype>

#include <cctype>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cmath>

#include <gmp.h>
#include <ios>
#include <optional>
#include <memory>
//#include <utility>
#include <variant>
#include <functional>

#include <string_view>
#include <string>
#include <gmpxx.h>
#include <iostream>
#include <fstream>

#include <vector>
#include <unordered_set>
#include <unordered_map>



constexpr auto WAIT_FOR_EXIT = 0;
constexpr auto REQUIRE_SEMICOLON = 1;

const char* TEXT =
"_print <sint64> 42;\n"
"var x: sint64 = 3;\n"
"_print x + 5;\n"
"'hello world'+=0x03_f.6p9====y\n"
"YES 'big long\n"
"string' END\n"
;

int UPDATE_TEXT() {
    std::ifstream my_ifs("/mnt/shared/Projects/fix-semantics-final/source.txt", std::ios::binary);
    
    if (!my_ifs)
        return -1;

    my_ifs.seekg(0, std::ios::end);
    size_t count = my_ifs.tellg();
    my_ifs.seekg(0, std::ios::beg);

    char* p = new char[count + 1];
    my_ifs.read(p, count);
    p[count] = '\0';

    TEXT = p;

    return 0;
}



/*
    utils
*/

void do_indent(std::ostream& os, size_t indent) {
    while (indent--)
        os << "  ";
}

namespace std {
    mpf_class pow(const mpf_class& base, const mpf_class& exp) {
        if (exp < 0)
            return 1 / std::pow(base, -exp);

        mpf_class r;
        mpf_pow_ui(r.get_mpf_t(), base.get_mpf_t(), exp.get_ui());
        return r;
    }
}



namespace BiN { 

    struct IPrintable {
        virtual void print(std::ostream& os, size_t indent = 0) const = 0;
        virtual ~IPrintable() = default;
    };

    template<class T>
    class IStream {
    public:
        virtual ~IStream() = default;

        virtual T peek() = 0;
        virtual T eat() = 0;

        virtual size_t new_checkpoint() = 0;
        virtual void goto_checkpoint(size_t k) = 0;

        virtual void reset() = 0;
    };



    template<class T>
    class VectorStream : public IStream<T> {
    private:
        size_t pos = 0;

    public:
        std::vector<T> data{};

        VectorStream(std::vector<T>&& v)
            : data(std::move(v))
        {
        }

        VectorStream() {}

        virtual T peek() override {
            if (pos < data.size())
                return data[pos];

            return T{};
        }

        virtual T eat() override {
            if (pos < data.size())
                return data[pos++];

            return T{};
        }

        virtual size_t new_checkpoint() override {
            return pos;
        }

        virtual void goto_checkpoint(size_t k) override {
            pos = k;
        }

        virtual void reset() override {
            pos = 0;
        }
    };

}



/*
    global error system
*/

namespace diagnostics {

    struct FatalExit {
        std::string_view message;
        std::optional<int> exit_code;
    };
    [[noreturn]] void exit_fatal(FatalExit data) {
        std::cerr << "FATAL ERROR:\n"
            << data.message << std::endl;

        if (data.exit_code)
            exit(data.exit_code.value());
        else
            exit(EXIT_FAILURE);
    }

    struct FaultExit {
        std::optional<std::string_view> message;
        std::optional<int> exit_code;
    };
    [[noreturn]] void exit_fault(FaultExit data) {
        std::cerr << "COMPILER FAILURE:";

        if (data.message)
            std::cerr << '\n'
                << data.message.value() << std::endl;
        else
            std::cerr << " unspsecified" << std::endl;

        if (data.exit_code)
            exit(data.exit_code.value());
        else
            exit(EXIT_FAILURE);
    }

    [[noreturn]] void exit_todo(std::string_view message) {
        std::cerr << "UNIMPLEMENTED FEATURE:\n"
            << message << std::endl;

        exit(EXIT_FAILURE);
    }



    enum DiagnosticKind {
        FATAL,
        BLOCKING,
        RECOVERED,
        INFO
    };

    enum class ErrorLevel {
        ERROR,
        WARNING,
        INFO,
        IGNORE
    };

    using ErrorCode = std::vector<uint32_t>;

    std::string code_to_string(const ErrorCode& code) {
        std::string r{};
        
        bool first{true};

        for (const auto& v : code) {
            if (!first)
                r += '.';
            else
                first = false;
            r += std::to_string(v);
        }

        return r;
    }



    class Diagnostic;
    using DiagnosticPtr = std::shared_ptr<Diagnostic>;



    struct SourceRange {
        std::string src_name;
        size_t start;
        size_t end;
    };

    struct SourceReference {
        SourceRange range;
        size_t exact;
        std::string label;
    };

    struct TextEdit {
        SourceRange range;
        std::string replacement;
    };



    struct Diagnostic : public BiN::IPrintable {
        
        Diagnostic(DiagnosticKind k, ErrorLevel l = ErrorLevel::ERROR)
            : level(l), kind(k)
        {
            switch (l) {
                case ErrorLevel::ERROR:     header = "ERROR"; break;
                case ErrorLevel::WARNING:   header = "WARNING"; break;
                case ErrorLevel::INFO:      header = "INFO"; break;
                case ErrorLevel::IGNORE:    header = "IGNORE"; break;
            }
            switch (k) {
                case DiagnosticKind::FATAL:     header += " (fatal)"; break;
                case DiagnosticKind::BLOCKING:  header += " (blocking)"; break;
                default: break;
            }
        }

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << header << "(code: "<< code_to_string(error_code) << ")\n";
        }
   
        DiagnosticKind kind;
        ErrorLevel level;
        ErrorCode error_code{};

        std::string header;

    };



    struct Stage {
        std::string name;
        std::vector<DiagnosticPtr> errors{};
    };

    struct State {
      
        std::vector<Stage> stages{};

    } current_state{};

    DiagnosticPtr push(DiagnosticKind kind, const ErrorCode& code) {
        if (current_state.stages.empty())
            exit_fault({
                "diagnostics::current_state.stages was empty when trying to push diagnostic\n"
            });
        
        ErrorLevel level = 
            (kind == RECOVERED) ? ErrorLevel::WARNING
            : (kind == INFO) ? ErrorLevel::IGNORE
            : ErrorLevel::ERROR
            ;
        auto r = std::make_shared<Diagnostic>(kind, level);
        r->error_code = code;

        std::vector<DiagnosticPtr>& current_v = current_state.stages.back().errors;
               
        current_v.push_back(r);
        return current_v.back();
    }

    DiagnosticPtr get_last() {
        std::vector<DiagnosticPtr>& current_v = current_state.stages.back().errors;

        if (current_v.empty())
            exit_fault({
                "diagnostics::current_state.stages.back() was empty when trying to get last element"
            });

        return current_v.back();
    }

    Stage& new_stage(std::string name) {
        Stage r{};

        r.name = name;

        current_state.stages.push_back(std::move(r));
        return current_state.stages.back();
    }

    
}



/*
    global constants
*/

namespace constants {

    const struct {
        uint32_t TOKENIZATION = 1;
        uint32_t PARSING = 2;
        uint32_t PARSING_2 = 3;
        uint32_t HIR = 4;
        uint32_t MIR = 5;
        uint32_t EXEC = 6;
    } stage_code{};

}



/*
    real tokenizer
*/

namespace tokens3 {

    namespace errors {
        
        const struct {
            uint32_t MAIN{1};

            uint32_t INVALID_DIGIT_MAIN{1};
            uint32_t INVALID_DIGIT_FOR_BASE{1};
            uint32_t INVALID_DIGIT_OVERALL{2};

            uint32_t MULTIPLE_DOT{2};
            uint32_t EMPTY_PART{3};
        } malformed_num_c;
        diagnostics::DiagnosticPtr malformed_num() {


            diagnostics::exit_todo("errors related to malformed numbers");
        }

    }



    //straight from ChatGPT
    template<class T>
    bool parse_num(std::string_view text, T& result) {

        auto digit_value = [](char c)->char {
            if ('0'<=c && c<='9')
                return c - '0';

            if ('a' <= c && c <= 'f')
                return 10 + (c - 'a');

            if ('A' <= c && c <= 'F')
                return 10 + (c - 'A');

            return -1;
        };


        uint16_t base = 10;
        size_t i = 0;

        if (text.size() > 2 && text[0] == '0')
            switch (std::tolower(static_cast<unsigned char>(text[1]))) {
            case 'x': base = 16; i = 2; break;
            case 'o': base = 8;  i = 2; break;
            case 'q': base = 4;  i = 2; break;
            case 'b': base = 2;  i = 2; break;
            case 'd': base = 10; i = 2; break;
        }

        // Parse one number using the selected base.
        auto parse_part = [&](std::string_view part, T& value) -> bool {
            if (part.empty())
                return false;

            T integer = 0;
            T fraction = 0;
            T divisor = 1;
            bool dot = false;

            bool neg = tolower(part.back()) == 'n';
            if (neg)
                part.remove_suffix(1);

            for (char c : part) {
                if (c == '_')
                    continue;

                if (c == '.') {
                    if (dot)
                        return false;

                    // Preserve the old behavior for integral types.
                    T a = 0.1;
                    if (a == 0)
                        break;

                    dot = true;
                    continue;
                }

                int digit = digit_value(c);

                if (digit < 0 || digit >= base)
                    return false;

                if (dot) {
                    divisor *= base;
                    fraction += static_cast<T>(digit) / divisor;
                }
                else {
                    integer = integer * base + digit;
                }
            }

            value = integer + fraction;
            
            if (neg)
                value = -value;

            return true;
        };

        // Find the optional p/P exponent separator.
        size_t p = text.find_first_of("pP", i);

        std::string_view number_part = text.substr(
            i,
            p == std::string_view::npos ? p : p - i
        );

        T value = 0;

        if (!parse_part(number_part, value))
            return false;

        // No exponent: ordinary number.
        if (p == std::string_view::npos) {
            result = value;
            return true;
        }   

        // Parse the exponent using the same base.
        size_t exponent_start = p + 1;
        //bool negative_exponent = false;

        /*if (exponent_start < text.size() && text[exponent_start] == '-') {
            negative_exponent = true;
            ++exponent_start;
        }*/

        T exponent = 0;

        if (!parse_part(text.substr(exponent_start), exponent))
            return false;

        /*if (negative_exponent)
            exponent = -exponent;
        */

        result = value * static_cast<T>(
            std::pow(static_cast<T>(base), exponent)
        );

        return true;
    }



    struct Token {
        std::string value{};
        
        enum Kind {
            END,
            NUMBER,
            IDENT,
            RESERVED,
        } kind {END};

        std::string src_name {"auto generated"};

        size_t index{0};
        size_t end{0};

        size_t line{0};
        size_t col {0};

    };
    
    using TokenStream = BiN::VectorStream<Token>;



    struct Tokenizer {

        std::unordered_set<char> ws_chars{
            ' ', '\t', '\n', '\r', '\f', '\v'
        };
        std::unordered_set<std::string> compound_strings{};
        std::unordered_set<std::string> keywords{};



        int digit_value(char c) {
            if (c >= '0' and '9' >= c)
                return c - '0';

            if (c >= 'a' and 'f' >= c)
                return c - 'a' + 10;

            if (c >= 'A' and 'F' >= c)
                return c - 'A' + 10;

            return -1;
        }



        TokenStream tokenize(std::string_view src, std::string_view src_name) {
            TokenStream result{};

            size_t index{0};

            size_t line{1};
            size_t col{1};

            bool ENCOUNTER_END{false};



            auto skip_ws = [&]() -> bool {
                while (index < src.length() and ws_chars.count(src[index])) {
                    char c = src[index++];

                    if (c == '\n') {
                        line++;
                        col = 1;
                    }
                    else {
                        col++;
                    }
                }

                return ENCOUNTER_END = index < src.length();
            };



            while (!ENCOUNTER_END and skip_ws()) {
                std::string r_string{};

                size_t cache_start{ index };

                auto eat_cache = [&]()->void {
                    r_string += std::string_view(&src[cache_start], index - cache_start);
                    cache_start = index;
                };

                auto peek = [&]()->char {

                    if (ENCOUNTER_END = index >= src.length())
                        return '\0';

                    while (src[index] == '\\') {
                        if (cache_start != index)
                            eat_cache();

                        switch (src[++index]) {
                        case 'n': r_string += '\n'; break;
                        case 'r': r_string += '\r'; break;
                        case 't': r_string += '\t'; break;

                        default: r_string += src[index]; break;
                        }

                        cache_start = ++index;
                    }

                    //preparser commands
                    if (src[index] == '#') {
                        diagnostics::exit_todo("preparser commands using hashtags");
                    }

                    return src[index];
                };

                auto eat = [&]()->void {
                    if (ENCOUNTER_END = index >= src.length())
                        return;

                    col++;

                    if(src[index++] == '\n') {
                        line++;
                        col = 1;
                    }
                };
                
                Token token{
                    .src_name = std::string(src_name),
                    .index = index,
                    .line = line,
                    .col = col,
                };

                auto push_token = [&](Token::Kind kind)->void {
                    token.kind = kind;
                    token.end = index;
                    result.data.push_back(token);
                };



                char c = peek();

                auto is_compound = [&](std::string_view s)->bool {
                    for (const auto& proposal : compound_strings) {
                        if (proposal.starts_with(s))
                            return true;
                    }
                    return false;
                };

                auto is_ident = [&](char c)->bool {
                    return
                        (c != '\0')
                        and (!ws_chars.count(c))
                        and (!is_compound(std::string_view(&c, 1)))
                        ;
                };

                //preparser commands
                if (c == '#')
                {
                    diagnostics::exit_todo("preparser commands using hashtags");
                }
                //numbers
                if ('9'>=c and c>='0')
                {
                    auto is_numchar = [&](char c)->bool {
                        if (c == '\0')
                            return false;

                        /*return
                            (digit_value(c) != -1)
                            or (c == '.')
                            or (c == '_')
                            ;
                        */
                        return
                            (!is_compound(std::string_view(&c, 1)) and !ws_chars.count(c))
                            or (c == '_')
                            or (c == '.')
                            ;
                    };

                    for (char d = c; is_numchar(d); d = peek())
                        eat();

                    eat_cache();
                    token.value = std::move(r_string);
                    push_token(Token::NUMBER);
                }
                //quoted identifiers
                else if (c == '"' or c == '\'')
                {
                    col++;
                    cache_start = ++index;

                    for (char d = peek(); d != c and !ENCOUNTER_END; d = peek())
                        eat();
                    eat_cache();

                    index++;
                    col++;

                    token.value = std::move(r_string);
                    push_token(Token::IDENT);
                }
                //special characters
                else if (is_compound(std::string_view(&c, 1)))
                {
                    eat();
                    std::string s {std::string_view(&c, 1)};
                    while (true) {
                        s += peek();

                        if (!is_compound(s))
                            break;

                        eat();
                    }

                    eat_cache();

                    token.value = std::move(r_string);
                    push_token(Token::RESERVED);
                }
                //identifiers and keywords
                else
                {
                    for (char d = c; is_ident(d); d = peek())
                        eat();
                    eat_cache();

                    Token::Kind kind = keywords.count(r_string) ? Token::RESERVED : Token::IDENT;

                    token.value = std::move(r_string);
                    push_token(kind);
                }
            }



            {
                Token last{};

                last.src_name = src_name;
                last.line = line;
                last.col = col;

                last.value = "<eof>";

                result.data.push_back(last);
            }

            return result;
        }
    };

}



/*
    Intermediate Rerpresentation
*/

namespace mir {
    
    using Node = std::variant<>;

}



/*
    ST Interpreter stack machine
*/

namespace interpreter {

}



/*
    semantic tree (painful)
*/

namespace semanticTree {

    class ExprNode;
    //very important that it is a shared_ptr and not a unique_ptr
    //represent references to immmutable nodes
    using ExprPtr = std::shared_ptr<const ExprNode>;
    struct TypeInfo;

    enum OperatorKind {
        PREFIX,
        SUFFIX,
        BINARY,
        OTHER
    };



    namespace errors {
        
        const struct {
            uint32_t MAIN{1};

            uint32_t NOTHING_FOUND{1};
        } operator_misuse_c{};
        diagnostics::DiagnosticPtr operator_misuse(OperatorKind kind, std::string_view name) {
            

            diagnostics::exit_todo("errors related to operator misuse");
        }

        const struct {
            uint32_t MAIN{2};

            uint32_t NOTHING_FOUND{1};
        } type_mismatch_c{};
        diagnostics::DiagnosticPtr type_mismatch(const ExprNode& expr, TypeInfo* target) {
            

            diagnostics::exit_todo("errors related to type type missmatches");
        }

    }



    /*struct OperatorInfo {
        using PrefixCheck = std::function<ExprPtr(ExprPtr)>;
        using SuffixCheck = std::function<ExprPtr(ExprPtr)>;
        using BinaryCheck = std::function<ExprPtr(ExprPtr, ExprPtr)>;

        std::unordered_map<std::string_view, PrefixCheck> prefix_operators{};
        std::unordered_map<std::string_view, SuffixCheck> suffix_operators{};
        std::unordered_map<std::string_view, BinaryCheck> binary_operators{};
        std::unordered_map<std::string_view, BinaryCheck> binary_operators_reverse{};

        std::unordered_map<std::string_view, ExprPtr> members{};
        std::function<ExprPtr(std::string_view)> member_operator = nullptr;

        std::unordered_map<std::string_view, void(*)()> other_operators{};

        std::function<ExprPtr(ExprPtr)> get_size = nullptr;
    };*/



    struct TypeInfo {
    public:

        virtual ~TypeInfo() = default;

        virtual bool equals(TypeInfo* other) {
            return this == other;
        }

        //OperatorInfo operators;

        virtual std::function<ExprPtr()> to_type(ExprPtr self, TypeInfo* target) {
            if (equals(target))
                return [self](void)->ExprPtr {
                    return self;
                };
            return nullptr;
        }

        virtual std::function<ExprPtr(void)> from(ExprPtr other);

    };



    struct ErrorType : public TypeInfo {
        virtual bool equals(TypeInfo* other) override {
            //prevent cascading type errors
            return true;
        }
    } error_type;

    class ErrorExpr;
    ExprPtr make_error_expr();



    class ExprNode : public std::enable_shared_from_this<ExprNode>, public BiN::IPrintable {
    public:
        virtual ~ExprNode() = default;

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "node\n";
        }

        TypeInfo* type_info = nullptr;

        /*virtual ExprPtr prefix_operator(std::string_view key) const {
            auto& overload_ops = operators.prefix_operators;
            auto& type_ops = type_info->operators.prefix_operators;

            auto iter = overload_ops.find(key);
            if (iter != overload_ops.end())
                return iter->second(shared_from_this());

            iter = type_ops.find(key);
            if (iter != type_ops.end())
                return iter->second(shared_from_this());

            //TODO: use proper error
            std::cerr << "invalid operator use\n";
            return make_error_expr();
        }

        virtual ExprPtr suffix_operator(std::string_view key) const {
            auto& overload_ops = operators.suffix_operators;
            auto& type_ops = type_info->operators.suffix_operators;

            auto iter = overload_ops.find(key);
            if (iter != overload_ops.end())
                return iter->second(shared_from_this());

            iter = type_ops.find(key);
            if (iter != type_ops.end())
                return iter->second(shared_from_this());

            //TODO: use proper error
            std::cerr << "invalid operator use\n";
            return make_error_expr();
        }

        virtual ExprPtr binary_operator(std::string_view key, ExprPtr rhs) const {
            auto& overload_ops = operators.binary_operators;
            auto& type_ops = type_info->operators.binary_operators;
            auto& r_overload_ops = rhs->operators.binary_operators_reverse;
            auto& r_type_ops = rhs->type_info->operators.binary_operators_reverse;

            auto iter = overload_ops.find(key);
            if (iter != overload_ops.end())
                return iter->second(shared_from_this(), rhs);

            iter = r_overload_ops.find(key);
            if (iter != r_overload_ops.end())
                return iter->second(shared_from_this(), rhs);
            
            //always check for the type operators last, overloads take priority
            iter = type_ops.find(key);
            if (iter != type_ops.end())
                return iter->second(shared_from_this(), rhs);

            iter = r_type_ops.find(key);
            if (iter != r_type_ops.end())
                return iter->second(shared_from_this(), rhs);

            //TODO: use proper error
            std::cerr << "invalid operator use\n";
            return make_error_expr();
        }

        virtual ExprPtr member_operator(std::string_view key) const {
            auto& overload_members = operators.members;
            auto& overload_op = operators.member_operator;
            auto& type_members = type_info->operators.members;
            auto& type_op = type_info->operators.member_operator;

            auto iter = overload_members.find(key);
            if (iter != overload_members.end())
                return iter->second;

            if (overload_op)
                return overload_op(key);

            iter = type_members.find(key);
            if (iter != type_members.end())
                return iter->second;

            if (type_op)
                return type_op(key);

            //TODO: use proper error
            std::cerr << "invalid member access\n";
            return make_error_expr();
        }*/

        /*virtual ExprPtr get_size() const {

            auto f = operators.get_size;
            if (f)
                return f(shared_from_this());

            f = type_info->operators.get_size;
            if (f)
                return f(shared_from_this());

            diagnostics::exit_todo("errors for the following scenario: cannot get size of expression");
            return make_error_expr();
        }*/

        virtual ExprPtr apply(std::vector<ExprPtr> args) const {
            diagnostics::exit_todo("errors for invalid apply");
            return make_error_expr();
        }

        virtual ExprPtr member(size_t hash) const {
            diagnostics::exit_todo("errors for invalid member");
            return make_error_expr();
        }
        
        virtual ExprPtr expect(TypeInfo* target) const {

            if (type_info->equals(target))
                return shared_from_this();
            
            auto f = to_type(target);
            if (f)
                return f();

            f = type_info->to_type(shared_from_this(), target);
            if (f)
                return f();

            f = target->from(shared_from_this());
            if (f)
                return f();

            //TODO: use proper error
            std::cerr << "type error. No conversion available :(\n";
            return make_error_expr();
        }

        virtual std::optional<mpf_class> comptime_value() const {
            return std::nullopt;
        }

        virtual void emit_IR() const {} //TODO! change to virtual ir::Node emit_IR() = 0;
        virtual void interpret() const {}; //TODO! change to virtual void interpret(interpreter::State) = 0;

    protected:
        //OperatorInfo operators{};

        virtual std::function<ExprPtr()> to_type(TypeInfo* target) const {
            return nullptr;
        }
    };



    std::function<ExprPtr()> TypeInfo::from(ExprPtr other) {
        if (equals(other->type_info))
            return [other]()->ExprPtr {
                return other;
            };
        return nullptr;
    }



    //as permissive as possible to prevent cascading errors
    class ErrorExpr : public ExprNode {
    public:

        ErrorExpr() {
            type_info = &error_type;
        }

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "error_expression\n";
        }

        /*virtual ExprPtr prefix_operator(std::string_view key) const override {
            return shared_from_this();
        }

        virtual ExprPtr suffix_operator(std::string_view key) const override {
            return shared_from_this();
        }

        virtual ExprPtr binary_operator(std::string_view key, ExprPtr rhs) const override {
            return shared_from_this();
        }

        virtual ExprPtr member_operator(std::string_view key) const override {
            return shared_from_this();
        }

        virtual ExprPtr get_size() const override {
            return this->shared_from_this();
        }*/

        virtual ExprPtr apply(std::vector<ExprPtr> args) const override {
            return shared_from_this();
        }

        virtual ExprPtr member(size_t hash) const override {
            return shared_from_this();
        }

    protected:
        virtual std::function<ExprPtr()> to_type(TypeInfo* target) const override {
            return [this]() -> ExprPtr {
                return this->shared_from_this();
            };
        }
    };

    ExprPtr make_error_expr() {
        return std::make_shared<ErrorExpr>();
    }

}



/*
    parse tree fundamentals
*/

namespace fundamentalTypes {

    struct LitNumber : public semanticTree::TypeInfo {

    } lit_number{};

    struct VoidType : public semanticTree::TypeInfo {
        
    } void_type{};

}



/*
    parse tree
*/

namespace parseTree {

    namespace errors {

        uint32_t ENCOUNTER_END_MAIN{2};

        const struct {
            uint32_t MAIN{1};

            uint32_t DIFF_VALUE{1};
            uint32_t DIFF_KIND{2};

            uint32_t ENCOUNTER_END{1};
        } expected_token_c{};
        diagnostics::DiagnosticPtr expected_token(const tokens3::Token& got, const tokens3::Token& expected) {
            
            diagnostics::ErrorCode code;

            if (got.kind == tokens3::Token::END) {
                code = {constants::stage_code.PARSING, ENCOUNTER_END_MAIN, expected_token_c.ENCOUNTER_END};
            } else {
                code = {constants::stage_code.PARSING, expected_token_c.MAIN};

                if (got.kind == expected.kind)
                    code.push_back(expected_token_c.DIFF_VALUE);
                else
                    code.push_back(expected_token_c.DIFF_KIND);
            }

            diagnostics::DiagnosticPtr r = diagnostics::push(diagnostics::RECOVERED, code);

            //TODO: message with components

            return r;
        }

    }



    class Parser;
    class Expr;



    class NameNode : public BiN::IPrintable {
        std::vector<tokens3::Token> path;
        std::vector<tokens3::Token> args;
        
    public:
        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            bool first = true;
            for (const auto& tok : path) {
                if (!first) os << "::";
                first = false;
                os << tok.value;
            }
            os << "\n";
        }

    };



    class NumberNode : public BiN::IPrintable {
    public:
        tokens3::Token token;
        bool isAuto = false;

        virtual void print(std::ostream& os, size_t indent = 0) const {
            do_indent(os, indent);

            if (isAuto)
                os << "auto";
            else
                os << token.value;
        }
    };



    class NameState;



    class TypeNode : public BiN::IPrintable {

    };

    class InvalidType : public TypeNode {
    public:
        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "<invalid type>\n";
        }
    };

    class IdentifierType : public TypeNode {
    public:
        std::unique_ptr<NameNode> name;

        IdentifierType(std::unique_ptr<NameNode> name)
            : name(std::move(name))
        {
        }

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            name->print(os, indent);
        }
    };



    class Expr : public BiN::IPrintable {
    public:
        virtual semanticTree::ExprPtr semantics(NameState&) = 0;

        virtual void pre_check(NameState&) {
            //actually do nothing
        }
    };

    class InvalidExpr : public Expr {
    public:
        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "invalid expr\n";
        }

        virtual semanticTree::ExprPtr semantics(NameState&) override {
            return semanticTree::make_error_expr();
        }
    };

    class VoidExpr : public Expr {
    public:
        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "void\n";
        }

        struct VoidSemantics : public semanticTree::ExprNode {

            VoidSemantics() {
                type_info = &fundamentalTypes::void_type;
            }
            
            virtual void print(std::ostream& os, size_t indent = 0) const override {
                do_indent(os, indent);
                os << "void\n";
            }

        };

        virtual semanticTree::ExprPtr semantics(NameState&) override {
            return std::make_shared<VoidSemantics>();
        }
    };

    class NumberExpr : public Expr {
    public:
        tokens3::Token token;
        NumberExpr(tokens3::Token tok)
            : token(tok)
        {}

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            double a;
            tokens3::parse_num(token.value, a);
            os << "number: " << a << "\n";
        }

        struct NumberSemantics : public semanticTree::ExprNode {

            NumberSemantics(std::string_view s)
                : value(s)
            {
                type_info = &fundamentalTypes::lit_number;
            }

            virtual void print(std::ostream& os, size_t indent = 0) const override {
                do_indent(os, indent);
                os << "litteral number\n";
            }

            virtual std::optional<mpf_class> comptime_value() const override {
                mpf_class r;
                if (tokens3::parse_num(value, r))
                    return r;
                else
                    return std::nullopt;
            }

        private:
            std::string value;
        };

        virtual semanticTree::ExprPtr semantics(NameState&) override {
            return std::make_shared<NumberSemantics>(token.value);
        }
    };

    class IdentifierExpr : public Expr {
    public:
        std::unique_ptr<NameNode> name;
        IdentifierExpr(std::unique_ptr<NameNode> n)
            : name(std::move(n))
        {
        }

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);
            os << "identifier: ";
            name->print(os);
        }
    };



    class Program : public BiN::IPrintable {
    public:
        std::vector<std::unique_ptr<Expr>> content;

        virtual void print(std::ostream& os, size_t indent = 0) const override {
            do_indent(os, indent);

            os << "Program:\n";

            for (const auto& node : content)
                node->print(os, indent + 1);
        }

        struct SemanticProgram {
            std::vector<semanticTree::ExprPtr> content{};
        };

        SemanticProgram semantics(NameState& state) {

            for (const auto& expr : content)
                expr->pre_check(state);

            SemanticProgram r{};

            for (const auto& expr : content)
                r.content.emplace_back(expr->semantics(state));

            return r;
        }
    };



    class NameState {

    };


    
    class Parser {
    public:

        using TokenStreamPtr = std::unique_ptr<BiN::IStream<tokens3::Token>>;

        TokenStreamPtr stream;

        Parser(TokenStreamPtr s)
            : stream(std::move(s))
        {
        }

        using Kind = tokens3::Token::Kind;



        void parse_expect(std::string_view str) {
            auto t = stream->peek();

            if (t.kind != Kind::RESERVED or t.value != str)
                errors::expected_token(t, {
                    .value = std::string(str),
                    .kind = Kind::RESERVED
                });
            else
                stream->eat();
        }



        bool parse_if_eq(std::string_view str) {
            auto t = stream->peek();
            if (t.value == str and t.kind == Kind::IDENT) {
                stream->eat();
                return true;
            }
            return false;
        }



        std::unique_ptr<Expr> parse_expr(int prio = 0) {
            std::unique_ptr<Expr> result;

            auto first = stream->peek();

            if (first.kind == Kind::RESERVED)
            {


            }
            else if (first.kind == Kind::NUMBER)
            {
                stream->eat();
                result = std::make_unique<NumberExpr>(first);
            }
            else if (first.kind == Kind::IDENT)
            {

            }
            else
            {
                stream->eat();
                result = std::make_unique<InvalidExpr>();
            }
            
            /*
            auto tok = stream.peek();
            auto iter = lang.suffixOperators.find(tok.value);

            while (iter != lang.suffixOperators.end() and iter->second->prio > prio) {
                stream.eat();
                const auto op = *iter->second;

                if (op.parse != nullptr) {

                    result = (*op.parse)(*this, std::move(result));

                }
                else if (op.binary) {

                    auto r = std::make_unique<BinaryExpr>();
                    r->expr = std::move(result);
                    r->second = parseExpr(op.prio);
                    r->canDeclare = r->expr->canDeclare or r->second->canDeclare;
                    result = std::move(r);

                }
                else {

                    auto r = std::make_unique<SuffixOperatorExpr>();
                    r->expr = std::move(result);
                    r->canDeclare = r->expr->canDeclare;
                    result = std::move(r);

                }

                tok = stream.peek();
                iter = lang.suffixOperators.find(tok.value);
            }
            */

            //legacy optional semicolon from V1
            if (!REQUIRE_SEMICOLON)
                parse_if_eq(";");

            return result;
        }


        
        Program parse_program() {
            Program result{};

            while (stream->peek().kind != Kind::END) {
                result.content.push_back(
                    parse_expr()
                );
                //semicolons are for noobs
                if (REQUIRE_SEMICOLON)
                    parse_expect(";");
            }

            return result;
        }
    };
}



/*
    user
*/

int main(int argc, char** argv) {
    std::cout << "Hello, world!\n";



    if (UPDATE_TEXT() != 0)
        std::cerr << "could not open file :(\n";


    
    if (1){
        std::cout << "tokenizer3 test:\n";

        tokens3::Tokenizer tz{};

        tz.compound_strings = {

            "(", ")",
            "{", "}",
            "[", "]",

            ";",

            "&",
            "|",

            "+",
            "-",
            "*",
            "/",

            "===",
            "<",
            "<=",
            ">",
            ">=",

            "::",

            "...",

            "'", "\"",
        };

        tz.keywords = {
            "_print",
            "var",
        };



        //std::string text = " 2p3n + my\\ var ";



        tokens3::TokenStream tokens = tz.tokenize(TEXT, "test soruce");

        std::cout << "tokens:\n";
        for (const auto& tok : tokens.data)
            std::cout << tok.value << "\t" << tok.col << '\n';

        /*long double number;
        tokens3::parse_num(tokens.data[0].value, number);
        std::cout << "number: " << number << '\n';*/
    } 



    if (1) {
        std::cout << "number test:\n";

        mpf_class a;

        tokens3::parse_num("0d1.02p3n", a);
        std::cout << a << '\n';

        tokens3::parse_num("2np3n", a);
        std::cout << a << '\n';
    }



    if (0) {
        std::cout << "tree test:\n";

        tokens3::Token n1 = {
            .value = "10.0",
            .kind = tokens3::Token::NUMBER,
        };

        auto e = std::make_unique<parseTree::NumberExpr>(n1);
        //e->print(std::cout);

        parseTree::NameState my_state{};
        e->pre_check(my_state);
        semanticTree::ExprPtr x = e->semantics(my_state);

        x = x->expect(&fundamentalTypes::lit_number);
        //x = x->suffix_operator("&");

        x->print(std::cout);
        std::cout << x->comptime_value().value() << '\n';
    }



    if (WAIT_FOR_EXIT) {
        char c;
        std::cout << "\nenter anything to exit: ";
        std::cin >> c;
    }

    return 0;
}
