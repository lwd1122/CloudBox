# CloudBox · C 语言个人文件服务

在本机浏览器中整理文件。服务端用 C11 实现 HTTP 请求处理、线程池、用户会话、分片读写和分享控制。网页用原生 HTML、CSS、JavaScript 编写，在编译时嵌入程序。编译后运行 Windows 版无需单独安装数据库、Python 或 Node.js。

![CloudBox 文件管理页面](docs/dashboard.png)

## 快速开始

1. 先按[构建说明](#从源码构建)编译。Windows 10/11 x64 用户可在项目根目录双击 **启动CloudBox.bat**，保留服务窗口。浏览器没有自动打开时，访问 [本机首页](http://127.0.0.1:8787/)。
2. 点 **注册账号**。账号使用 3–32 位英文字母、数字、下划线或短横线。推荐使用至少 8 位的独立演示密码，后端按 UTF-8 校验 8–128 字节。没有预置账号，也没有找回密码功能。
3. 点 **创建示例文件**，在空白根目录生成两个文件夹、一张风景图片、一份 Markdown 笔记和一份 CSV。示例由本机生成，可以删除。
4. 结束时在服务窗口按 Ctrl+C。下次从同一目录启动，原账号和文件仍在。

若端口已占用，在解压目录打开 PowerShell 执行 `.\build\cloudbox.exe --port 8899 --open`。更改端口后重新登录，原分享地址也要换端口。直接运行 exe 时可以指定 `--db demo.db`，默认相对当前工作目录。

**访问范围**　仅监听 127.0.0.1。可以在同一台电脑的无痕窗口演示分享。其他电脑和手机无法通过这条链接访问。程序未提供 TLS、公网限流、磁盘加密或异地备份，请用非敏感测试文件，避免直接映射到公网。

## 三分钟演示

- 在首页上传一个较大的测试文件，例如 100 MiB 的视频。在右下角点暂停。当前分片结束后停止，尚未开始的批量文件需重新选择。
- 刷新网页，打开传输列表，点续传并选择原文件。前端重新读取已经上传的部分，对比分片摘要，核对通过后只上传缺少的部分。文件较小可能来不及暂停，可以用开发者工具限制上传速度。
- 选中文件名可预览小型文本或图片。点击下载图标保存副本。用 `Get-FileHash .\原文件名` 和 `Get-FileHash .\副本文件名` 对比两份文件的 SHA-256。
- 创建 1 小时分享，在无痕窗口粘贴链接下载。撤销后再次访问可看到 404。进入操作记录查看当前账号的最近 100 条记录。

## 功能和边界

| 模块 | 行为 |
| --- | --- |
| 文件空间 | 多级目录、重命名、文件移动、收藏、全局搜索、分类与排序、列表和网格视图 |
| 上传 | 拖放、多选顺序上传、1 MiB 分片、暂停与手动续传。可取消未完成任务 |
| 下载 | 完整文件和单个 HTTP 字节区间，支持跨片及后缀区间 |
| 回收站 | 文件和空文件夹可还原。原目录不存在则放入根目录，重名时先改名或移走占用项 |
| 分享 | 1 小时、1 天或 7 天。每个文件同时一个有效链接，移入回收站后失效 |
| 预览 | PNG、JPEG、WebP、GIF 最大 8 MiB，TXT、MD、JSON、CSV、C 源码等最大 128 KiB |
| 配额 | 单文件最大 4 GiB，每账号 10 GiB、最多 2,000 项。回收站和未完成任务按声明大小占用额度，受实际剩余磁盘容量限制 |

数据库默认是 `cloudbox.db`，含用户、会话、分享、日志和文件内容。先停止服务，再将数据库和同名的 `-wal`、`-shm` 文件（若存在）复制到独立目录备份。恢复时用独立空目录，避免覆盖现有数据。永久删除可释放逻辑配额，数据库文件可能保留空闲页供后续写入复用。请勿提交数据库到代码仓库。

## 源码导航

| 路径 | 阅读重点 |
| --- | --- |
| [src/main.c](src/main.c) | 监听、等待首字节、线程池、过载处理与退出 |
| [src/http.c](src/http.c) | HTTP/1.1 解析、请求体边界、静态资源和响应 |
| [src/auth.c](src/auth.c) | 注册、密码派生、会话创建和注销 |
| [src/db.c](src/db.c) | 建表、参数绑定、事务辅助函数和状态快照 |
| [src/api.c](src/api.c) | 分片提交、配额、回收站与分享 |
| [src/download.c](src/download.c) | 授权检查、区间计算与按片发送 |
| web、scripts | 网页源码与静态资源嵌入工具 |
| tests | API 集成测试、浏览器端到端测试、下载基准测试 |

## 从源码构建

### Windows

使用 MSYS2 UCRT64 的 GCC。准备 Python 3.10+ 和下列 MSYS2 包，在 UCRT64 终端中安装依赖。

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-openssl
```

将 MSYS2 下的 `ucrt64\bin` 加入当前 PowerShell 的 PATH，确保 `gcc --version` 和 `python --version` 可用。在项目根目录执行以下命令。

```powershell
.\build.ps1
.\build\cloudbox.exe --open
```

系统仅有 Python 启动器时可用 `.\build.ps1 -Python py`。修改 web 文件后需重新构建。启动脚本优先运行 build 下的新程序。

### Linux

建议 Ubuntu 24.04。需要支持 JSON 和线程的 SQLite 3.38+、OpenSSL、Python 3、GCC 和 CMake。以下为源码构建路径，附有 GitHub Actions 工作流。可在 [GitHub Actions](https://github.com/lwd1122/CloudBox/actions/workflows/linux.yml) 查看 Linux 构建与测试结果。

```sh
sudo apt update
sudo apt install build-essential cmake libsqlite3-dev libssl-dev python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/cloudbox --port 8787
```

在同机浏览器访问 http://127.0.0.1:8787/ 。Linux 版使用 epoll 等待首字节，Windows 使用 WSAPoll。两端均由工作线程执行阻塞式收发。

## 文档与测试

[设计与接口](docs/设计与接口.md) · [测试与实测数据](docs/测试报告.md) · [登录页截图](docs/login.png)

图标采用 Lucide，相关许可及 Windows 链接库声明见 [licenses](licenses/)。
