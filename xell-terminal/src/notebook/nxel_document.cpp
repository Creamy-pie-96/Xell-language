#include "nxel_document.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <random>
#include <sstream>

namespace xterm
{
    namespace
    {
        struct JVal
        {
            enum class Kind
            {
                Null,
                Bool,
                Number,
                String,
                Array,
                Object
            };
            Kind kind = Kind::Null;
            bool boolVal = false;
            double numVal = 0.0;
            std::string strVal;
            std::vector<JVal> arrVal;
            std::map<std::string, JVal> objVal;

            const JVal *get(const std::string &k) const
            {
                if (kind != Kind::Object)
                    return nullptr;
                auto it = objVal.find(k);
                return (it == objVal.end()) ? nullptr : &it->second;
            }

            std::string asString(const std::string &def = "") const
            {
                return (kind == Kind::String) ? strVal : def;
            }

            int asInt(int def = -1) const
            {
                return (kind == Kind::Number) ? static_cast<int>(numVal) : def;
            }
        };

        class JParser
        {
        public:
            explicit JParser(const std::string &src) : s_(src) {}

            bool parse(JVal &out)
            {
                skipWs();
                if (!parseValue(out))
                    return false;
                skipWs();
                return true;
            }

        private:
            const std::string &s_;
            size_t i_ = 0;

            void skipWs()
            {
                while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])))
                    ++i_;
            }

            bool parseValue(JVal &out)
            {
                skipWs();
                if (i_ >= s_.size())
                    return false;
                char c = s_[i_];
                if (c == '{')
                    return parseObject(out);
                if (c == '[')
                    return parseArray(out);
                if (c == '"')
                {
                    out = JVal{};
                    out.kind = JVal::Kind::String;
                    return parseString(out.strVal);
                }
                if (c == 't' && s_.compare(i_, 4, "true") == 0)
                {
                    i_ += 4;
                    out = JVal{};
                    out.kind = JVal::Kind::Bool;
                    out.boolVal = true;
                    return true;
                }
                if (c == 'f' && s_.compare(i_, 5, "false") == 0)
                {
                    i_ += 5;
                    out = JVal{};
                    out.kind = JVal::Kind::Bool;
                    out.boolVal = false;
                    return true;
                }
                if (c == 'n' && s_.compare(i_, 4, "null") == 0)
                {
                    i_ += 4;
                    out = JVal{};
                    out.kind = JVal::Kind::Null;
                    return true;
                }
                if (c == '-' || std::isdigit(static_cast<unsigned char>(c)))
                {
                    size_t start = i_;
                    if (s_[i_] == '-')
                        ++i_;
                    while (i_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[i_])) ||
                                              s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E' ||
                                              s_[i_] == '+' || s_[i_] == '-'))
                    {
                        ++i_;
                    }
                    out = JVal{};
                    out.kind = JVal::Kind::Number;
                    try
                    {
                        out.numVal = std::stod(s_.substr(start, i_ - start));
                    }
                    catch (...)
                    {
                        out.numVal = 0.0;
                    }
                    return true;
                }
                return false;
            }

            bool parseString(std::string &out)
            {
                if (i_ >= s_.size() || s_[i_] != '"')
                    return false;
                ++i_;
                out.clear();
                while (i_ < s_.size())
                {
                    char c = s_[i_++];
                    if (c == '"')
                        return true;
                    if (c == '\\' && i_ < s_.size())
                    {
                        char e = s_[i_++];
                        switch (e)
                        {
                        case '"':
                            out.push_back('"');
                            break;
                        case '\\':
                            out.push_back('\\');
                            break;
                        case '/':
                            out.push_back('/');
                            break;
                        case 'n':
                            out.push_back('\n');
                            break;
                        case 'r':
                            out.push_back('\r');
                            break;
                        case 't':
                            out.push_back('\t');
                            break;
                        case 'b':
                            out.push_back('\b');
                            break;
                        case 'f':
                            out.push_back('\f');
                            break;
                        case 'u':
                        {
                            if (i_ + 4 <= s_.size())
                            {
                                unsigned int cp = 0;
                                std::istringstream iss(s_.substr(i_, 4));
                                iss >> std::hex >> cp;
                                i_ += 4;
                                if (cp < 0x80)
                                    out.push_back(static_cast<char>(cp));
                                else if (cp < 0x800)
                                {
                                    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                                    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                }
                                else
                                {
                                    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                                    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                                }
                            }
                            break;
                        }
                        default:
                            out.push_back(e);
                            break;
                        }
                    }
                    else
                    {
                        out.push_back(c);
                    }
                }
                return false;
            }

            bool parseArray(JVal &out)
            {
                if (i_ >= s_.size() || s_[i_] != '[')
                    return false;
                ++i_;
                out = JVal{};
                out.kind = JVal::Kind::Array;
                skipWs();
                if (i_ < s_.size() && s_[i_] == ']')
                {
                    ++i_;
                    return true;
                }
                while (i_ < s_.size())
                {
                    JVal elem;
                    if (!parseValue(elem))
                        return false;
                    out.arrVal.push_back(std::move(elem));
                    skipWs();
                    if (i_ < s_.size() && s_[i_] == ',')
                    {
                        ++i_;
                        continue;
                    }
                    if (i_ < s_.size() && s_[i_] == ']')
                    {
                        ++i_;
                        return true;
                    }
                    return false;
                }
                return false;
            }

            bool parseObject(JVal &out)
            {
                if (i_ >= s_.size() || s_[i_] != '{')
                    return false;
                ++i_;
                out = JVal{};
                out.kind = JVal::Kind::Object;
                skipWs();
                if (i_ < s_.size() && s_[i_] == '}')
                {
                    ++i_;
                    return true;
                }
                while (i_ < s_.size())
                {
                    skipWs();
                    std::string key;
                    if (!parseString(key))
                        return false;
                    skipWs();
                    if (i_ >= s_.size() || s_[i_] != ':')
                        return false;
                    ++i_;
                    JVal val;
                    if (!parseValue(val))
                        return false;
                    out.objVal[key] = std::move(val);
                    skipWs();
                    if (i_ < s_.size() && s_[i_] == ',')
                    {
                        ++i_;
                        continue;
                    }
                    if (i_ < s_.size() && s_[i_] == '}')
                    {
                        ++i_;
                        return true;
                    }
                    return false;
                }
                return false;
            }
        };
    } // namespace

    std::string NxelDocument::generateCellId()
    {
        static std::mt19937 rng(static_cast<unsigned int>(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        static constexpr char kHex[] = "0123456789abcdef";
        std::string id(8, '0');
        for (int i = 0; i < 8; ++i)
            id[i] = kHex[rng() % 16];
        return id;
    }

    std::string NxelDocument::currentIsoTimestamp()
    {
        auto now = std::chrono::system_clock::now();
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &tt);
#else
        gmtime_r(&tt, &utc);
#endif
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                      utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                      utc.tm_hour, utc.tm_min, utc.tm_sec);
        return std::string(buf);
    }

    std::string NxelDocument::jsonEscape(const std::string &s)
    {
        std::string out;
        out.reserve(s.size() + 16);
        for (unsigned char c : s)
        {
            switch (c)
            {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
                break;
            }
        }
        return out;
    }

    bool NxelDocument::parseJsonFlatObject(const std::string &json,
                                           std::string &cellId,
                                           std::string &status,
                                           std::string &stdoutText,
                                           std::string &stderrText,
                                           std::string &resultText,
                                           int &executionCount,
                                           std::string *promptTextOut)
    {
        JVal root;
        JParser p(json);
        if (!p.parse(root) || root.kind != JVal::Kind::Object)
            return false;

        if (const JVal *v = root.get("cell_id"))
            cellId = v->asString();
        if (const JVal *v = root.get("status"))
            status = v->asString();
        if (const JVal *v = root.get("stdout"))
            stdoutText = v->asString();
        if (const JVal *v = root.get("stderr"))
            stderrText = v->asString();
        if (const JVal *v = root.get("result"))
            resultText = v->asString();
        if (const JVal *v = root.get("execution_count"))
            executionCount = v->asInt(-1);
        if (promptTextOut)
        {
            if (const JVal *v = root.get("prompt"))
                *promptTextOut = v->asString();
        }
        return true;
    }

    bool NxelDocument::loadFromFile(const std::string &path)
    {
        filePath = path;
        cells.clear();
        dirty = false;

        std::ifstream f(path);
        if (!f.is_open())
        {
            metadata.title = std::filesystem::path(path).stem().string();
            metadata.created = currentIsoTimestamp();
            metadata.modified = metadata.created;
            NxelCell c;
            c.id = generateCellId();
            c.type = CellType::Code;
            cells.push_back(std::move(c));
            return false;
        }

        std::ostringstream ss;
        ss << f.rdbuf();
        std::string content = ss.str();

        if (content.empty())
        {
            metadata.title = std::filesystem::path(path).stem().string();
            metadata.created = currentIsoTimestamp();
            metadata.modified = metadata.created;
            NxelCell c;
            c.id = generateCellId();
            c.type = CellType::Code;
            cells.push_back(std::move(c));
            return true;
        }

        JVal root;
        JParser parser(content);
        if (!parser.parse(root) || root.kind != JVal::Kind::Object)
        {
            NxelCell c;
            c.id = generateCellId();
            c.type = CellType::Code;
            c.source = content;
            cells.push_back(std::move(c));
            return false;
        }

        if (const JVal *fmt = root.get("nxel_format"))
            nxelFormat = fmt->asString("1.0");

        if (const JVal *meta = root.get("metadata"))
        {
            if (const JVal *v = meta->get("title"))
                metadata.title = v->asString("Untitled");
            if (const JVal *v = meta->get("created"))
                metadata.created = v->asString();
            if (const JVal *v = meta->get("modified"))
                metadata.modified = v->asString();
            if (const JVal *v = meta->get("kernel"))
                metadata.kernel = v->asString("xell");
            if (const JVal *v = meta->get("kernel_version"))
                metadata.kernelVersion = v->asString("0.1");
        }
        if (metadata.title.empty())
            metadata.title = std::filesystem::path(path).stem().string();

        if (const JVal *arr = root.get("cells"))
        {
            if (arr->kind == JVal::Kind::Array)
            {
                for (const JVal &cj : arr->arrVal)
                {
                    if (cj.kind != JVal::Kind::Object)
                        continue;
                    NxelCell cell;
                    if (const JVal *v = cj.get("id"))
                        cell.id = v->asString();
                    if (cell.id.empty())
                        cell.id = generateCellId();

                    std::string typeStr = "code";
                    if (const JVal *v = cj.get("type"))
                        typeStr = v->asString("code");
                    cell.type = (typeStr == "markdown") ? CellType::Markdown : CellType::Code;

                    if (const JVal *v = cj.get("source"))
                        cell.source = v->asString();
                    if (const JVal *v = cj.get("execution_count"))
                        cell.executionCount = v->asInt(-1);

                    if (const JVal *outs = cj.get("outputs"))
                    {
                        if (outs->kind == JVal::Kind::Array)
                        {
                            for (const JVal &oj : outs->arrVal)
                            {
                                if (oj.kind != JVal::Kind::Object)
                                    continue;
                                CellOutput out;
                                if (const JVal *ot = oj.get("type"))
                                    out.type = ot->asString("stdout");
                                if (const JVal *tx = oj.get("text"))
                                    out.text = tx->asString();
                                if (out.type == "stderr")
                                    cell.lastError = true;
                                cell.outputs.push_back(std::move(out));
                            }
                        }
                    }

                    cells.push_back(std::move(cell));
                }
            }
        }

        if (cells.empty())
        {
            NxelCell c;
            c.id = generateCellId();
            c.type = CellType::Code;
            cells.push_back(std::move(c));
        }

        return true;
    }

    bool NxelDocument::saveToFile(const std::string &path)
    {
        if (metadata.created.empty())
            metadata.created = currentIsoTimestamp();
        metadata.modified = currentIsoTimestamp();

        std::ofstream f(path, std::ios::trunc);
        if (!f.is_open())
            return false;

        f << "{\n";
        f << "  \"nxel_format\": \"" << jsonEscape(nxelFormat) << "\",\n";
        f << "  \"metadata\": {\n";
        f << "    \"title\": \"" << jsonEscape(metadata.title) << "\",\n";
        f << "    \"created\": \"" << jsonEscape(metadata.created) << "\",\n";
        f << "    \"modified\": \"" << jsonEscape(metadata.modified) << "\",\n";
        f << "    \"kernel\": \"" << jsonEscape(metadata.kernel) << "\",\n";
        f << "    \"kernel_version\": \"" << jsonEscape(metadata.kernelVersion) << "\"\n";
        f << "  },\n";
        f << "  \"cells\": [\n";

        for (size_t ci = 0; ci < cells.size(); ++ci)
        {
            const auto &c = cells[ci];
            f << "    {\n";
            f << "      \"id\": \"" << jsonEscape(c.id.empty() ? generateCellId() : c.id) << "\",\n";
            f << "      \"type\": \"" << (c.type == CellType::Markdown ? "markdown" : "code") << "\",\n";
            f << "      \"source\": \"" << jsonEscape(c.source) << "\",\n";
            f << "      \"outputs\": [";
            if (!c.outputs.empty())
            {
                f << "\n";
                for (size_t oi = 0; oi < c.outputs.size(); ++oi)
                {
                    const auto &o = c.outputs[oi];
                    f << "        {\n";
                    f << "          \"type\": \"" << jsonEscape(o.type) << "\",\n";
                    f << "          \"text\": \"" << jsonEscape(o.text) << "\"\n";
                    f << "        }" << (oi + 1 < c.outputs.size() ? "," : "") << "\n";
                }
                f << "      ";
            }
            f << "],\n";
            if (c.executionCount >= 0)
                f << "      \"execution_count\": " << c.executionCount << ",\n";
            else
                f << "      \"execution_count\": null,\n";
            f << "      \"metadata\": {}\n";
            f << "    }" << (ci + 1 < cells.size() ? "," : "") << "\n";
        }

        f << "  ]\n";
        f << "}\n";

        if (!f.good())
            return false;

        filePath = path;
        dirty = false;
        return true;
    }
} // namespace xterm
