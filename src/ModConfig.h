#pragma once

#include <string>
#include <string_view>

namespace GgstTraining
{
    struct Config
    {
        bool enabled = true;
        int mode = 3;
        int localSide = 0;
        int charaId = 0;
        int colorId = 0;

        int fajiGoodFirst = 3;
        int fajiGoodLast = 5;
        int delayTechTargetStrike = 12;
        int delayTechTargetCrush = 7;
        int delayTechTolerance = 1;

        bool requireTrainingMode = true;
        bool overlayEnabled = true;
        int overlayHeight = 200;
        int overlayScale = 160;
        int diagnosticsIntervalSeconds = 10;
        bool logResults = true;
    };

    bool ParseConfigJson(std::string_view json, Config& config, std::string& error);
    void ValidateConfig(Config& config);
    bool ConfigsEqual(const Config& left, const Config& right);
    std::string DefaultConfigJson();
}
