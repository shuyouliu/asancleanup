# 阿三清理 AsanCleanup

一个只做三件事的 Windows 清理工具：**看清谁开机自动跑**、**看清硬盘被谁吃了**、**看清同样的文件存了几份**。删除动作全部交给用户点，默认走回收站，可撤销。

纯 Win32 + Direct2D 手写界面，MinGW 静态编译成单个 exe（438 KB），**无第三方库、无网络请求、无广告、无后台常驻**。整个程序的逻辑就是"列举 → 排序 → 给你看 → 你决定"。

![启动项](docs/screenshots/startup.png)

## 三个页面

### 1. 启动项：谁在开机时自动跑

一个列表把机器上所有"开机就会自己起来"的东西摊开，并且说清楚来源：

| 来源 | 说明 |
| --- | --- |
| 注册表 | `HKCU` / `HKLM` 的 `Run`、`RunOnce`，含 32 位视图 |
| 启动文件夹 | 当前用户与公共启动目录，`.lnk` 会解析出真实目标 |
| 计划任务 | 只列登录/开机触发的，命令本身在 `C:\Windows` 下的系统任务跳过 |
| 自动服务 | 启动类型为自动的 win32 服务（驱动不算，避免把文件系统驱动误当启动项） |

每条显示：名称、发布者、真实可执行文件路径、命令行、来源与状态。失效项（文件已经不在了）会单独标出来。

- **移出启动**：注册表项/快捷方式搬到备份里，服务则把启动类型改成手动并停掉当前实例（不然这次开机它还在）。
- **恢复启动**：按备份写回原值。
- **永久删除**：二次确认后删除。
- 所有改动前写入 `win32/bin/data/startup-backup.tsv`，随时可查、可回滚。

> 想让某个软件"这次开机别起来、以后手动开"，用这里的「移出启动」就行，不需要卸载它。

### 2. 磁盘空间：硬盘被谁吃了

WinDirStat 那一套：扫描 → 目录树 + treemap + 最大文件榜。

![磁盘空间](docs/screenshots/disk.png)

- 左侧目录树按体积排序，带占比条，点一下右侧 treemap 就切到那个目录。
- 右侧 treemap 里每个色块就是一个子目录或一个大文件（`pagefile.sys`、`hiberfil.sys` 这种会单独成块），点块下钻，面包屑回退。
- 下方「最大的文件」全盘 Top 400（≥ 64 MB），双击直接在资源管理器里定位。
- 只读扫描，跳过符号链接/联接点，可随时停止；扫描是后台线程，切页面不打断。
- 选中后「删除到回收站」——删不删由你点，程序不会自己动手。

全盘扫 `C:`（本机 86 万个文件 / 222 GB）约 2-3 分钟，内存占用稳定在几十 MB。

### 3. 重复文件：同样的东西存了几份

按**内容**比，不看文件名：先按体积分桶，只有体积相同的候选才做流式哈希校验（8 线程），最后按 (体积, 哈希) 归组。

![重复文件](docs/screenshots/dupe.png)

- 可选最小体积（全部 / ≥1 MB / ≥10 MB / ≥100 MB）和类型（图片/视频/文档/音频/压缩包）。
- 每组展开能看到每个文件的时间与体积；「保留最新」「保留最旧」一键勾选其余副本。
- 底部实时显示"已选 N 个文件 · 可释放 X"，确认后移到回收站。

## 权限说明

普通权限下可用：用户级启动项、磁盘扫描、重复文件、回收站删除。

需要管理员（启动页左下角「以管理员身份重启」）：系统级注册表启动项、自动服务的启停、受保护目录的删除。程序不会偷偷提权，点了才提。

## 构建

需要 MinGW-w64（g++ + windres）。构建脚本会按下面顺序找工具链：

1. `toolchain/mingw/mingw64/bin/g++.exe`（本仓库内）
2. `../aiinfo/toolchain/mingw/mingw64/bin/g++.exe`（同级 aiinfo 仓库，默认本机路径 `D:\mywork\aiinfo`）
3. `where g++`（PATH）

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
```

产物：`win32\bin\AsanCleanup.exe`（静态链接，单文件，无需运行库）。

编译参数：`-Os -s -mwindows -static -static-libgcc -static-libstdc++ -fno-rtti -fno-exceptions -Wl,--gc-sections`。

## 目录结构

```
build.ps1              构建脚本（ASCII only，PowerShell 5.1 友好）
win32/src/
  common.h             公共类型、配置、声明
  main.cpp             入口、窗口、DPI、配置读写
  ui.cpp               侧栏与页面调度
  paint.cpp            Direct2D 绘制封装
  startup.cpp         启动项扫描与启用/禁用
  disk.cpp             磁盘扫描、目录树、treemap
  dupe.cpp             重复文件枚举与哈希
  util.cpp             路径、格式化、回收站、提权等
win32/res/             图标、清单、资源脚本
docs/screenshots/      README 用截图
tools/                 开发期小工具（截图、点击、只读占用扫描）
```

## 隐私

程序不联网、不上传任何数据、不写遥测。配置与备份只落在本机：

- 配置：`win32\bin\AsanCleanup.ini`（不可写时退到 `%LOCALAPPDATA%\AsanCleanup`）
- 启动项备份：`win32\bin\data\startup-backup.tsv`

## 已知限制

- 只支持 Windows 10/11 x64。
- 磁盘扫描跳过 reparse point（不跟符号链接转圈），所以 `C:\Users\All Users` 这类联接点不会重复计入。
- 重复文件默认按内容哈希比较，不做逐字节比对（xxHash64 级别，误判概率可以忽略）。
- 服务类启动项的"移出启动"需要管理员权限。

## 协议

MIT，见 [LICENSE](LICENSE)。

- 主仓库（Gitee）：<https://gitee.com/shuyouliu/ah-san-system-cleanup>
- 镜像仓库（GitHub）：<https://github.com/shuyouliu/asancleanup>