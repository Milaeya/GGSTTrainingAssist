// 模式判定单测：只依赖 gamebridge/PlayerInfoMode.h，不需要 SDK / Windows。
#include "gamebridge/PlayerInfoMode.h"

#include <cstdio>
#include <cstring>

namespace
{
    int g_passed = 0;
    int g_failed = 0;

    bool Expect(bool condition, const char* name)
    {
        if (condition)
        {
            ++g_passed;
            return true;
        }
        ++g_failed;
        std::printf("FAIL: %s\n", name);
        return false;
    }

    void PutU8(unsigned char* info, uint32_t offset, uint8_t value)
    {
        info[offset] = value;
    }

    void PutU32(unsigned char* info, uint32_t offset, uint32_t value)
    {
        std::memcpy(info + offset, &value, sizeof(value));
    }

} // namespace

struct FInfoBytes
{
    unsigned char data[0xA0];
};

static FInfoBytes MakeInfoBytes(uint8_t chara, uint8_t color, uint32_t status,
                                uint32_t localSlot)
{
    FInfoBytes out{};
    unsigned char* info = out.data;
    PutU8(info, GGST::kBPI_MemberTypeOffset, 1);
    PutU8(info, GGST::kBPI_CharaOffset, chara);
    PutU8(info, GGST::kBPI_ColorOffset, color);
    PutU8(info, 0x34, color);
    PutU32(info, GGST::kBPI_IdleFlagOffset,
           status == GGST::kBPI_SceneStatusBattle ? 0 : GGST::kBPI_IdleFlagValue);
    PutU32(info, GGST::kBPI_SceneStatusOffset, status);
    PutU32(info, GGST::kBPI_SceneFlagOffset,
           status == GGST::kBPI_SceneStatusBattle ? 0 : GGST::kBPI_IdleFlagValue);
    PutU32(info, GGST::kBPI_PlayerCountOffset, 2);
    PutU32(info, GGST::kBPI_LocalSlotOffset, localSlot);
    return out;
}

int main()
{
    using namespace GGST;

    // 字段读取与逆向表一致
    const FInfoBytes p1 = MakeInfoBytes(0x10, 5, kBPI_SceneStatusBattle,
                                        kBPI_LocalSlotHuman);
    const FPlayerInfoSnapshot s = ReadPlayerInfo(p1.data);
    Expect(s.valid, "info valid");
    Expect(s.memberType == 1, "member type = 1");
    Expect(s.charaId == 0x10, "JKO chara id");
    Expect(s.colorId == 5, "color id");
    Expect(s.colorCopy == 5, "redundant color copy");
    Expect(s.idleFlag == 0, "battle idle flag = 0");
    Expect(s.sceneStatus == kBPI_SceneStatusBattle, "battle scene status");
    Expect(s.sceneFlag == 0, "battle scene flag = 0");
    Expect(s.playerCount == 2, "player count = 2");
    Expect(s.localSlot == kBPI_LocalSlotHuman, "local human slot");

    // 训练场 / 本地离线：P1 是人、CPU 是 0 → Offline
    const FInfoBytes cpu = MakeInfoBytes(0x03, 1, kBPI_SceneStatusBattle, 0);
    FPlayerInfoSnapshot infos[2] = { ReadPlayerInfo(p1.data), ReadPlayerInfo(cpu.data) };
    Expect(ClassifyRunMode(infos) == ERunMode::Offline, "training is offline");
    Expect(TrainingGateAllows(infos), "training gate allows offline");

    // 本地双人对战：两侧都是人 → Offline
    const FInfoBytes p2 = MakeInfoBytes(0x02, 0, kBPI_SceneStatusBattle,
                                        kBPI_LocalSlotHuman);
    infos[1] = ReadPlayerInfo(p2.data);
    Expect(ClassifyRunMode(infos) == ERunMode::Offline, "local versus is offline");

    // 排位 / 网战：两侧 0x60 都是 0 → Online，训练闸门必须拦住
    const FInfoBytes online1 = MakeInfoBytes(0x10, 5, kBPI_SceneStatusBattle, 0);
    const FInfoBytes online2 = MakeInfoBytes(0x01, 0, kBPI_SceneStatusBattle, 0);
    infos[0] = ReadPlayerInfo(online1.data);
    infos[1] = ReadPlayerInfo(online2.data);
    Expect(ClassifyRunMode(infos) == ERunMode::Online, "ranked is online");
    Expect(!TrainingGateAllows(infos), "training gate blocks online");
    Expect(std::strcmp(RunModeName(ERunMode::Online), "Online") == 0,
           "run mode name");

    // 菜单：0x38=1、0x3C=0x01000000 → Idle，同样不能跑训练判定
    const FInfoBytes idle1 = MakeInfoBytes(0, 0, 1, 0);
    const FInfoBytes idle2 = MakeInfoBytes(0, 0, 1, 0);
    infos[0] = ReadPlayerInfo(idle1.data);
    infos[1] = ReadPlayerInfo(idle2.data);
    Expect(ClassifyRunMode(infos) == ERunMode::Idle, "menu is idle");
    Expect(!TrainingGateAllows(infos), "training gate blocks idle");

    // 读数缺失：退回旧的训练场对象判据（不误伤离线训练）
    infos[0] = ReadPlayerInfo(nullptr);
    infos[1] = ReadPlayerInfo(online2.data);
    Expect(ClassifyRunMode(infos) == ERunMode::Unknown, "missing info is unknown");
    Expect(TrainingGateAllows(infos), "unknown falls back to legacy gate");

    // 空指针读数不崩
    const FPlayerInfoSnapshot empty = ReadPlayerInfo(nullptr);
    Expect(!empty.valid && empty.sceneStatus == 0 && empty.localSlot == 0,
           "null info stays empty");

    std::printf("playerinfo mode tests: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
