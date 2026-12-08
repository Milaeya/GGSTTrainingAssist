#include "ModConfig.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace GgstTraining
{
    namespace
    {
        const char* SkipWhitespace(const char* cursor)
        {
            while (*cursor == ' ' || *cursor == '\t' || *cursor == '\r' || *cursor == '\n')
                ++cursor;
            return cursor;
        }

        const char* FindValue(std::string_view json, std::string_view key)
        {
            std::string needle;
            needle.reserve(key.size() + 2);
            needle.push_back('"');
            needle.append(key);
            needle.push_back('"');

            const auto keyPosition = json.find(needle);
            if (keyPosition == std::string_view::npos)
                return nullptr;

            const char* cursor = json.data() + keyPosition + needle.size();
            cursor = SkipWhitespace(cursor);
            if (*cursor != ':')
                return nullptr;
            return SkipWhitespace(cursor + 1);
        }

        bool ReadInteger(std::string_view json, std::string_view key, int& value)
        {
            const char* cursor = FindValue(json, key);
            if (!cursor)
                return false;

            char* end = nullptr;
            const long parsed = std::strtol(cursor, &end, 10);
            if (end == cursor)
                return false;

            value = static_cast<int>(parsed);
            return true;
        }

        bool ReadBoolean(std::string_view json, std::string_view key, bool& value)
        {
            const char* cursor = FindValue(json, key);
            if (!cursor)
                return false;

            if (std::strncmp(cursor, "true", 4) == 0)
            {
                value = true;
                return true;
            }
            if (std::strncmp(cursor, "false", 5) == 0)
            {
                value = false;
                return true;
            }

            int numeric = 0;
            if (!ReadInteger(json, key, numeric))
                return false;
            value = numeric != 0;
            return true;
        }

        int ClampInteger(int value, int minimum, int maximum)
        {
            return std::clamp(value, minimum, maximum);
        }
    }

    bool ParseConfigJson(std::string_view json, Config& config, std::string& error)
    {
        if (json.size() >= 3
            && static_cast<unsigned char>(json[0]) == 0xEF
            && static_cast<unsigned char>(json[1]) == 0xBB
            && static_cast<unsigned char>(json[2]) == 0xBF)
        {
            json.remove_prefix(3);
        }

        const auto first = json.find_first_not_of(" \t\r\n");
        const auto last = json.find_last_not_of(" \t\r\n");
        if (first == std::string_view::npos || json[first] != '{' ||
            last == std::string_view::npos || json[last] != '}')
        {
            error = "config must be one JSON object";
            return false;
        }

        Config parsed;
        ReadBoolean(json, "enabled", parsed.enabled);
        ReadInteger(json, "mode", parsed.mode);
        ReadInteger(json, "localSide", parsed.localSide);
        ReadInteger(json, "charaId", parsed.charaId);
        ReadInteger(json, "colorId", parsed.colorId);

        ReadInteger(json, "fajiGoodFirst", parsed.fajiGoodFirst);
        ReadInteger(json, "fajiGoodLast", parsed.fajiGoodLast);
        ReadInteger(json, "delayTechTargetStrike", parsed.delayTechTargetStrike);
        ReadInteger(json, "delayTechTargetCrush", parsed.delayTechTargetCrush);
        ReadInteger(json, "delayTechTolerance", parsed.delayTechTolerance);

        ReadBoolean(json, "requireTrainingMode", parsed.requireTrainingMode);
        ReadBoolean(json, "overlayEnabled", parsed.overlayEnabled);
        ReadInteger(json, "overlayHeight", parsed.overlayHeight);
        ReadInteger(json, "overlayScale", parsed.overlayScale);
        ReadInteger(json, "diagnosticsIntervalSeconds", parsed.diagnosticsIntervalSeconds);
        ReadBoolean(json, "logResults", parsed.logResults);

        ValidateConfig(parsed);
        config = parsed;
        error.clear();
        return true;
    }

    void ValidateConfig(Config& config)
    {
        config.mode = ClampInteger(config.mode, 0, 3);
        config.localSide = ClampInteger(config.localSide, -1, 1);
        config.charaId = ClampInteger(config.charaId, -1, 255);
        config.colorId = ClampInteger(config.colorId, -1, 255);

        config.fajiGoodFirst = ClampInteger(config.fajiGoodFirst, 1, 60);
        config.fajiGoodLast = ClampInteger(config.fajiGoodLast, 1, 60);
        if (config.fajiGoodFirst > config.fajiGoodLast)
            std::swap(config.fajiGoodFirst, config.fajiGoodLast);

        config.delayTechTargetStrike = ClampInteger(config.delayTechTargetStrike, 1, 60);
        config.delayTechTargetCrush = ClampInteger(config.delayTechTargetCrush, 1, 60);
        config.delayTechTolerance = ClampInteger(config.delayTechTolerance, 0, 10);

        config.overlayHeight = ClampInteger(config.overlayHeight, 0, 2000);
        config.overlayScale = ClampInteger(config.overlayScale, 20, 500);
        config.diagnosticsIntervalSeconds = ClampInteger(config.diagnosticsIntervalSeconds, 0, 3600);
    }

    bool ConfigsEqual(const Config& left, const Config& right)
    {
        return left.enabled == right.enabled
            && left.mode == right.mode
            && left.localSide == right.localSide
            && left.charaId == right.charaId
            && left.colorId == right.colorId
            && left.fajiGoodFirst == right.fajiGoodFirst
            && left.fajiGoodLast == right.fajiGoodLast
            && left.delayTechTargetStrike == right.delayTechTargetStrike
            && left.delayTechTargetCrush == right.delayTechTargetCrush
            && left.delayTechTolerance == right.delayTechTolerance
            && left.requireTrainingMode == right.requireTrainingMode
            && left.overlayEnabled == right.overlayEnabled
            && left.overlayHeight == right.overlayHeight
            && left.overlayScale == right.overlayScale
            && left.diagnosticsIntervalSeconds == right.diagnosticsIntervalSeconds
            && left.logResults == right.logResults;
    }

    std::string DefaultConfigJson()
    {
        return R"json({
  "_help": "GGST 训练场强化独立模组。修改后约 1 秒热更新，无需重启游戏。",
  "_mode": "0=关闭 1=只练F式跳 2=只练延迟拆 3=两项都练",
  "_localSide": "-1=按 charaId/colorId 自动识别 0=1P 1=2P",
  "enabled": true,
  "mode": 3,
  "localSide": 0,
  "charaId": 0,
  "colorId": 0,
  "fajiGoodFirst": 3,
  "fajiGoodLast": 5,
  "delayTechTargetStrike": 12,
  "delayTechTargetCrush": 7,
  "delayTechTolerance": 1,
  "requireTrainingMode": true,
  "overlayEnabled": true,
  "overlayHeight": 200,
  "overlayScale": 160,
  "diagnosticsIntervalSeconds": 10,
  "logResults": true
}
)json";
    }
}
