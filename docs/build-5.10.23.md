# 5.10.23 构建与交付口径

本文件记录把本分支构建成可直接运行产物的唯一口径，以及交付包的自检方式。口径偏差会导致“编译成功但双击无反应”。

## 1. 工具链

- MinGW-w64 g++ 11.5.0（`x86_64-posix-seh`，msvcrt 运行时）。
- 统一标志：`-O2 -s -static -finput-charset=UTF-8`。
- 界面程序追加：`-mwindows -municode`；状态口追加：`-municode`。

## 2. 静态链接是硬要求

`NotchMon.exe` 与 `nm.exe` 必须静态链接。缺少 `-static` 时产物会导入 `libstdc++-6.dll`、`libgcc_s_seh-1.dll`，而部署目录与系统 PATH 都没有这两个 DLL，运行即返回 `0xC0000135`（STATUS_DLL_NOT_FOUND），表现为双击没有任何窗口。

正确产物只应导入系统 DLL：`ADVAPI32 / comdlg32 / GDI32 / KERNEL32 / MSIMG32 / msvcrt / pdh / SHELL32 / USER32`。

## 3. 构建命令

```bash
g++ -O2 -s -static -mwindows -municode -finput-charset=UTF-8 \
    -o build/app/NotchMon.exe src/NotchMon.cpp src/nm_panel.cpp src/nm_exp.cpp \
    -lgdi32 -luser32 -lshell32 -lpdh -lole32 -loleaut32 -lpsapi -lmsimg32 -lcomdlg32

g++ -O2 -s -static -municode -finput-charset=UTF-8 -o build/app/nm.exe src/nm.cpp
```

`NotchMonSens.exe`、`NotchMonGuard.exe` 为独立小工具，入口是 `wWinMain`，构建加 `-mwindows -municode`；本轮未改动其源码，沿用基线产物（与已部署副本 SHA-256 一致）。

## 4. 自测与回归

```bash
# 八个 C++ 自测，零告警门禁
bash build-run-tests.sh

# 六个隔离根 Python 回归（脚本内 g++ 路径需指向项目内工具链）
python run-python-tests.py
```

## 5. 产物自检

```powershell
# 只读，不启动界面
powershell -NoProfile -ExecutionPolicy Bypass -File delivery\verify.ps1
```

自检做两件事：逐文件核对 `sha256.txt`；用 `Start-Process -Wait` 取 `NotchMon.exe /status` 的退出码与首行版本。首行出现 `NotchMon 5.10.23` 且 `status_exit=0` 才算通过。

## 6. 交付包结构

```
delivery\
  app\      NotchMon.exe nm.exe NotchMonSens.exe NotchMonGuard.exe NotchMon.ini
  docs\     响应测量设计与 schema、D3 合成帧通道口径
  tools\    只读观察器 response-a2-observe.exe、配对层 response-a2-pair.exe
  README.md 版本说明（含 5.10.23 段）
  sha256.txt / manifest.json / verify.ps1
```

## 7. 边界

- 包内不含安装器与计划任务注册脚本；部署到运行目录属独立动作。
- 状态口读的是用户级共享数据根，不是 exe 同级目录；在交付包目录里运行 `NotchMon.exe /status` 读到的是正在运行的界面进程写的快照，不是包内新起的实例。
- 整应用启动/退出验收需要单实例互斥空闲，界面进程在跑时无法进行。
