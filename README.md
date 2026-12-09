# GGST Training Assist

这是一个不依赖 Happy Game Life Controller 的《GUILTY GEAR -STRIVE-》训练场强化模组。
它通过 Unverum 安装的 UE4SS 加载，支持 F 式跳与延迟拆判定，并在角色头顶显示结果。

功能范围：

- F 式跳起跳帧判定
- 打击后 / 崩防后的延迟拆按键帧判定
- 同一动作窗口内两项训练的仲裁
- 角色头顶显示 `GOOD`、`MISS`、`FAIL`、提前/延后帧数和实测帧
- 结果与诊断日志
- JSON 配置，约 1 秒热更新

## 安装

1. 运行构建脚本生成 `build\GGSTTrainingAssist\`。
2. 将该文件夹放进 `Unverum\Mods\Guilty Gear -Strive-\`。
3. 在 Unverum 中勾选 `GGSTTrainingAssist`，点击 `Build`。
4. 启动游戏并进入训练场。

也可以直接安装：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File mods/GGSTTrainingAssist/build.ps1 `
  -Install "D:\Unverum\Mods\Guilty Gear -Strive-"
```

构建脚本会使用 Unverum 自带的：

```text
Unverum\Unverum\Dependencies\ue4ss\ue4ss.dll
```

如果 Unverum 安装在其他位置，可加 `-Ue4ssDll` 指定。

## 配置

首次启动会创建：

```text
%LOCALAPPDATA%\GGSTTrainingAssist\config.json
```

修改文件后约 1 秒生效。配置不放在 Unverum 的 `Mods\GGSTTrainingAssist\` 下，
因为 Unverum 每次 Build 都会重建该目录。

| 字段 | 默认值 | 说明 |
| --- | ---: | --- |
| `enabled` | `true` | 训练强化总开关 |
| `mode` | `3` | `1` 只练 F 式跳，`2` 只练延迟拆，`3` 双训练 |
| `localSide` | `0` | `0` 是 1P，`1` 是 2P，`-1` 按角色/配色自动识别 |
| `charaId` | `0` | `localSide=-1` 时用于识别自己 |
| `colorId` | `0` | 同上，配色 ID |
| `fajiGoodFirst` | `3` | F 式跳有效窗口起始帧 |
| `fajiGoodLast` | `5` | F 式跳有效窗口结束帧 |
| `delayTechTargetStrike` | `12` | 打击后拆投目标帧 |
| `delayTechTargetCrush` | `7` | 崩防后拆投目标帧 |
| `delayTechTolerance` | `1` | 延迟拆容差，单位为帧 |
| `requireTrainingMode` | `true` | 仅在离线训练场判定时生效（PlayerInfo 模式闸门 + 训练场对象） |
| `overlayEnabled` | `true` | 是否显示头顶文字 |
| `overlayHeight` | `200` | 头顶文字高度 |
| `overlayScale` | `160` | 字号百分比，`160` 表示 1.6 倍 |
| `diagnosticsIntervalSeconds` | `10` | 状态日志间隔，`0` 表示关闭 |
| `logResults` | `true` | 是否把训练结果写入日志 |

最小配置示例：

```json
{
  "enabled": true,
  "mode": 3,
  "localSide": 0,
  "fajiGoodFirst": 3,
  "fajiGoodLast": 5,
  "delayTechTargetStrike": 12,
  "delayTechTargetCrush": 7,
  "delayTechTolerance": 1
}
```

## 判定方式

F 式跳要求对手已经出招，本地角色从硬直恢复到可行动后，在配置窗口内实际离地。
只看是否起跳，不把防御中的无效方向输入当成成功。

延迟拆分为打击后与崩防后两个目标帧。窗口由目标帧和 `delayTechTolerance` 共同决定。
对手没有动作时不会算出一次训练结果。

模式闸门（`requireTrainingMode=true` 时）：读取 `BattlePlayerInfo[0/1]` 的原始字节。
`0x38=0x2600` 表示已开战；`0x60=0x00010001` 表示本地离线里的「人」（训练里 CPU 为 0），
网战/排位两侧都是 0。只要判定为 `Online` 或 `Idle`，训练判定和头顶文字一律关闭；
读数缺失（`Unknown`）时退回旧的训练场对象判据。

头顶文字：

- `FAJI GOOD` / `TECH GOOD`：落在目标窗口
- `FAJI -N`：比窗口早 N 帧
- `FAJI +N`：比窗口晚 N 帧
- `FAJI MISS`：窗口内没有起跳
- `FAJI FAIL`：时机在窗口内，但仍然被打或被投
- `TECH +N (14F)`：按键比窗口晚 N 帧，实测按键偏移为第 14 帧

## 日志与排障

日志位于：

```text
%LOCALAPPDATA%\GGSTTrainingAssist\GGSTTrainingAssist.log
```

常见检查项：

- Unverum Build 后确认游戏目录存在
  `RED\Binaries\Win64\Mods\GGSTTrainingAssist\dlls\main.dll`
- `mods.txt` 中应有 `GGSTTrainingAssist : 1`
- 日志出现 `standalone mod started` 表示 UE4SS 已调用模组入口
- 日志出现 `frameHook=fallback-poll` 表示渲染钩子未安装，模组会降级为 16 ms 轮询
- 日志里的 `PlayerInfo mode=...` 一行会打印两侧 `0x38` / `0x60` 的实测值：
  `Offline` 是本地离线、`Online` 是网战（不会判定）、`Idle` 是未开战
- 日志状态行持续显示 `inTraining=0` 时，当前对局没有通过模式闸门

## 构建开发版

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File mods/GGSTTrainingAssist/build.ps1
```

产物：

```text
mods\GGSTTrainingAssist\build\GGSTTrainingAssist\
mods\GGSTTrainingAssist\build\GGSTTrainingAssist-1.0.0.zip
```

构建脚本会先运行配置解析测试与 PlayerInfo 模式判定测试。跳过测试可加 `-SkipTests`。
