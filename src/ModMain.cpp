#include "CppUserModBaseCompat.hpp"
#include "ModRuntime.h"

namespace
{
    class GGSTTrainingAssistMod final : public RC::CppUserModBase
    {
    public:
        GGSTTrainingAssistMod()
        {
            ModName = L"GGST Training Assist";
            ModVersion = L"1.0.0";
            ModDescription = L"Faji jump and delayed throw tech training assistant";
            ModAuthors = L"Happy Game Life";
        }

        ~GGSTTrainingAssistMod() override
        {
            GgstTraining::StopMod();
        }

        auto on_unreal_init() -> void override
        {
            GgstTraining::StartMod();
        }
    };
}

extern "C" __declspec(dllexport) RC::CppUserModBase* start_mod()
{
    return new GGSTTrainingAssistMod();
}

extern "C" __declspec(dllexport) void uninstall_mod(RC::CppUserModBase* mod)
{
    delete mod;
}
