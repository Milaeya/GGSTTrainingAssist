#include "../src/ModConfig.h"

#include <iostream>
#include <string>

namespace
{
    bool Expect(bool condition, const char* message)
    {
        if (condition)
            return true;
        std::cerr << "FAIL: " << message << '\n';
        return false;
    }
}

int main()
{
    bool passed = true;
    GgstTraining::Config config;
    std::string error;

    const std::string defaults = GgstTraining::DefaultConfigJson();
    passed &= Expect(
        GgstTraining::ParseConfigJson(defaults, config, error),
        "default JSON did not parse");
    passed &= Expect(config.enabled, "default enabled mismatch");
    passed &= Expect(config.mode == 3, "default mode mismatch");
    passed &= Expect(config.delayTechTargetStrike == 12, "default delay tech mismatch");

    GgstTraining::Config bomConfig;
    const std::string withBom = "\xEF\xBB\xBF" + defaults;
    passed &= Expect(
        GgstTraining::ParseConfigJson(withBom, bomConfig, error),
        "UTF-8 BOM JSON did not parse");

    const std::string custom = R"json({
      "enabled": false,
      "mode": 1,
      "localSide": 1,
      "fajiGoodFirst": 8,
      "fajiGoodLast": 6,
      "overlayScale": 999
    })json";
    passed &= Expect(
        GgstTraining::ParseConfigJson(custom, config, error),
        "custom JSON did not parse");
    passed &= Expect(!config.enabled, "custom enabled mismatch");
    passed &= Expect(config.mode == 1, "custom mode mismatch");
    passed &= Expect(config.localSide == 1, "custom side mismatch");
    passed &= Expect(config.fajiGoodFirst == 6 && config.fajiGoodLast == 8,
                     "frame range was not normalized");
    passed &= Expect(config.overlayScale == 500, "overlay scale was not clamped");

    passed &= Expect(
        !GgstTraining::ParseConfigJson("[]", config, error),
        "non-object JSON was accepted");
    passed &= Expect(
        !GgstTraining::ParseConfigJson("{\"enabled\": true", config, error),
        "truncated JSON was accepted");

    if (!passed)
        return 1;

    std::cout << "Mod config tests passed\n";
    return 0;
}
