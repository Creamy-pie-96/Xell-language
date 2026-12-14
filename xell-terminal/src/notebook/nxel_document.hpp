#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace xterm
{
    enum class CellType
    {
        Code,
        Markdown
    };

    struct CellOutput
    {
        std::string type; // "stdout", "stderr", "result"
        std::string text;
    };

    struct NxelCell
    {
        std::string id;
        CellType type = CellType::Code;
        std::string source;
        std::vector<CellOutput> outputs;
        int executionCount = -1; // -1 == null

        // Runtime UI state (not serialized to .nxel)
        bool running = false;
        bool lastError = false;
        uint64_t runStartMs = 0;
        double lastDurationSec = -1.0;
        bool editingMarkdown = false;
    };

    struct NxelMetadata
    {
        std::string title = "Untitled";
        std::string created;
        std::string modified;
        std::string kernel = "xell";
        std::string kernelVersion = "0.1";
    };

    class NxelDocument
    {
    public:
        std::string nxelFormat = "1.0";
        NxelMetadata metadata;
        std::vector<NxelCell> cells;
        std::string filePath;
        bool dirty = false;

        bool loadFromFile(const std::string &path);
        bool saveToFile(const std::string &path);

        static std::string generateCellId();
        static std::string currentIsoTimestamp();
        static std::string jsonEscape(const std::string &s);
        static bool parseJsonFlatObject(const std::string &json,
                                        std::string &cellId,
                                        std::string &status,
                                        std::string &stdoutText,
                                        std::string &stderrText,
                                        std::string &resultText,
                                        int &executionCount,
                                        std::string *promptTextOut = nullptr);
    };
} // namespace xterm
