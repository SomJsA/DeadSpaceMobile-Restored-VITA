# Vita AOT 实验记录 · 2026-12-21

## 输入

本次实验使用本机已有的 iPhone 1.3.34 IPA，路径在仓库外。

- IPA 大小 `439,186,229` 字节
- IPA SHA-256 `038b64078ab5f05c8832b9f54dfdbecfca045fc4089668fba6c99e45eae7211a`
- `Payload/Dead Space.app/Dead Space` 大小 `18,428,848` 字节
- 来宾 ARMv7 Mach-O SHA-256 `4732db2574300a5407b783c72e0caa6002e961441379cbb86ef5780fa06d36f0`
- bundle ID `com.ea.deadspace.bv`
- bundle version `1.3.34`
- Mach-O entry `0x3af0`，ARM 状态

IPA 和生成的来宾文件没有写入 Git。`vita/prepare_aot_input.py` 只提取并校验
来宾可执行文件，接受独立 IPA，不要求 Android bundled IPA 外层哈希。

## 构建步骤

```powershell
Set-Location -LiteralPath 'F:\DeadSpaceMobile-Restored-VITA'
$env:VITASDK = 'F:\VitaSDK'

python -B vita\prepare_aot_input.py `
  --ipa 'F:\Virtual Machines\runs\DeadSpaceLegacy\R6-WinX86-20261202-093123\GuestInput-Installer\DeadSpace-1.3.34.ipa' `
  --output 'F:\VitaSDK-install\dsmr-aot-input-20261221-run2'

python -B vita\guest_aot\translate.py `
  --input 'F:\VitaSDK-install\dsmr-aot-input-20261221-run2\aot-input.json' `
  --output 'F:\VitaSDK-install\dsmr-aot-generated-20261221-run3' `
  --limit 100000 --seed 0x8c4008 --seed 0x8c39cc `
  --translation-history 'F:\VitaSDK-install\dsmr-aot-history-20261221-run3'

python -B vita\compile_aot.py `
  --sdk $env:VITASDK `
  --generated 'F:\VitaSDK-install\dsmr-aot-generated-20261221-run3' `
  --output 'F:\VitaSDK-install\dsmr-aot-objects-20261221-run4'

python -B vita\prepare_guest_image.py `
  --manifest 'F:\VitaSDK-install\dsmr-aot-input-20261221-run2\aot-input.json' `
  --output 'F:\VitaSDK-install\dsmr-guest-memory-20261221-run2.bin'

python -B vita\build_aot_vpk.py `
  --sdk $env:VITASDK `
  --objects 'F:\VitaSDK-install\dsmr-aot-objects-20261221-run4\objects' `
  --output 'F:\VitaSDK-install\dsmr-aot-vpk-20261221-run12'
```

## 结果

VitaSDK 成功把 31 个 AOT C 源文件编译为 ARMv7 对象。该批次覆盖 21,228 条
ARM/Thumb 指令，21,226 条成功降级，`pending_targets=0`。Vita VPK 只含
`eboot.bin` 和 `sce_sys/param.sfo`，SHA-256 为
`d80acb773dd1f006f6fdb683337be456d4d2175ac3fabba18f8f27a54412dc2b`。

Vita3K 在外部状态目录中安装并启动该 VPK。将扁平化的来宾映像放入
`ux0:data/DeadSpaceMobileRestored/guest-memory.bin` 后，AOT 入口执行了 87 次
分派并停在 `DS_AOT_MISSING_PC`，PC 为 `0x008c1a04`。报告确认来宾映像已
加载，来宾哈希前四字节为 `4732db25`，映像基址为 `0x00001000`。

为观察导入边界，探针临时把 `dyld_stub_binder` 当作返回 0 的诊断旁路。该运行
命中了 5 次 binder，第一次参数为 `0x55b5`。从 Mach-O 的间接符号表核对到的
几个停点是 `0x008c4008` 对应 C++ vtable、`0x008bf7a0` 对应
`_UIApplicationMain`，以及当前的 `0x008c1a04` 对应 Boost 常量。这个旁路
只用于定位依赖，不能当作宿主实现或游戏运行结果。

随后对 Mach-O 的 `LC_DYLD_INFO` bind 流做了只读解析。该 IPA 有 12,967 个
外部 pointer bind，主要依赖 `___CFConstantStringClassReference`、Objective-C
类与 metaclass、C++ RTTI vtable、`___cxa_pure_virtual`、内存/stdio 函数和
`_UIApplicationMain`。这些符号仍没有 Vita 宿主地址，扁平化映像只用于诊断，
不会被当成正式游戏资源装入 VPK。

更早的 20,000 指令批次在真实来宾映像上停在 `0x008c4008`。该地址是 ARM
分支入口，加入 `--seed 0x8c4008` 后覆盖清单达到零 pending target。当前停点
表示来宾执行已经离开 AOT 翻译范围或返回到未建立的宿主入口，尚未接入 dyld、
Objective-C、UIKit、CoreGraphics、OpenGLES、音频和文件服务，因此不能称为游戏
可玩或进入第一章。

## 下一步

1. 在 C 宿主中实现 Mach-O 映像段映射、静态重定位和导入桩登记，替代当前只读
   的扁平化实验映像。
2. 将来源 `dyld.rs` 的 HLE thunk 表按 Vita C ABI 分阶段移植，先处理
   `__ZTV...`、`_UIApplicationMain` 和 binder 路径，并保留 PC、寄存器和 SVC 证据。
3. 接入 `ux0:data/DeadSpaceMobileRestored` 的资源读取、存档目录和最小
   OpenGL ES/VitaGL 呈现后，再评估第一帧和第一章验收。

## dyld/Objective-C 宿主推进记录

后续有界运行加入了只读解析的 dyld bind 符号表，并把绑定桩登记为外部 C 表。
`vita/generate_bindings.py` 从 Mach-O stub section 生成 `vita_bindings.h` 兼容的
查找表，运行时按来宾 PC 统计 Objective-C、GL、音频、文件和其它导入。

探针现在提供了最小的 `UIApplicationMain`、AppDelegate 类返回、`alloc/init`、
KVC nil 规则、`sharedApplication`、设备/屏幕/通知中心、窗口控制、锁对象、
内存与字符串服务，并把动态分配器构造回调接到 Vita 侧来宾堆。Vita3K 运行
已从早期 `0x003859c0` EASTL 哈希循环推进到后续游戏代码。代表性运行如下。

| VPK | 分派 | 统计 | 停点 |
| --- | ---: | --- | --- |
| `dsmr-aot-vpk-20261221-run40` | 5,175 | `objc=58`, `gl=0`, `audio=0`, `file=0` | `0x00387620` 缺失 AOT 根 |
| `dsmr-aot-vpk-20261221-run47` | 7,734 | `objc=77`, `gl=0`, `audio=0`, `file=0` | `0x0000b718` |
| `dsmr-aot-vpk-20261221-run54` | 56,686 | `objc=472`, `gl=0`, `audio=0`, `file=0` | `0xe5940024` at `0x0037ac98` |
| `dsmr-aot-vpk-20261221-run60` | 58,968 | `objc=497`, `gl=0`, `audio=0`, `file=0` | `0xe8bd0d00` at `0x003846f8` |

这些运行仍然是 AOT/宿主边界实验。它们证明真实来宾指令和导入路径继续执行，
没有证明游戏已经渲染画面、读取游戏资源、接受输入、播放音频或进入第一章。



## 延续运行记录

后续运行采用外部硬链接对象缓存和有界 Vita3K 状态目录，未把 IPA、来宾资源或存档复制进仓库。宿主已修正 Objective-C IMP 的 Thumb 模式恢复、EASTL 分配器哈希表节点、Foundation 路径与文件元数据选择子，并把 `load/save` 作为宿主对象操作处理。

最新可复现实验使用 VPK `F:\VitaSDK-install\dsmr-aot-vpk-20261226-nodefix141\dsmr-aot-probe.vpk`，SHA-256 为 `c85419455cc30a3caf4034b6b5e479d5a628b2371f781f4b79dbc5c7592fb6cb`，状态目录为 `F:\VitaSDK-install\dsmr-vita3k-state-aot-nodefix141`。运行执行 56,619 次分派后停在实验性 SjLj 旁路后的 `0x00589900`，原因是 `DS_AOT_MISSING_PC`。旁路只用于确认空异常帧的影响，不能作为正式运行时修复。Objective-C 尾部经过 `save`、EA 配置对象和 `stringWithFormat:`。该批次仍报告 `gl=0`、`audio=0`、`file=0`，没有真实画面或第一章证据。

VitaSDK 的 `vita-elf-create` 曾在包含 `save` 新 AOT 分片的 ELF 上崩溃。当前实验用宿主 `load/save` HLE 绕过该封装器缺陷，保留上一批可封装的 AOT 对象。
