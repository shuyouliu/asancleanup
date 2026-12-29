# 阿三软件源（本站点）

Windows 常用软件的**官方下载索引**。只收录官网地址与官方发布页，服务器上不放任何安装包。

## 两种打开方式

| 文件 | 说明 |
|---|---|
| `offline.html` | 单文件离线版，数据已内联，双击就能用，不联网也能搜 |
| `index.html` + `catalog.json` | 站点版，由 GitHub Pages 部署（需要起个本地服务或用 Pages 访问） |

本地预览站点版（任选一种）：

```powershell
# Python
cd site; python -m http.server 8080

# 或直接用 Node
npx serve site
```

然后打开 http://localhost:8080 。

## 目录

```
site/
├─ catalog.json           唯一数据源，一条一行，便于 diff
├─ index.html             站点页（搜索、分类、键盘操作）
├─ offline.html           构建产物：数据内联的单文件版
└─ tools/
   ├─ build_offline.py    由 index.html + catalog.json 生成 offline.html
   └─ check_links.py      逐条检查官方链接是否可用
```

## 怎么加一款软件

1. 在 `catalog.json` 的 `items` 末尾加一条，字段含义：

| 字段 | 说明 |
|---|---|
| `id` | 唯一标识，英文小写，用来做去重 |
| `name` / `en` | 中文名、英文名 |
| `cat` | 分类，必须是已有分类之一，新增分类会出现在筛选条上 |
| `vendor` | 厂商或作者 |
| `official` | 官网地址 |
| `dl` | 官方下载页或 release 页；没有单独下载页就填官网 |
| `license` | 开源 / 免费 / 免费版 / 付费 |
| `alias` | 搜索关键词，用空格分隔，建议放**拼音首字母**和常见叫法 |
| `note` | 一句话说明，写清“这是干什么的”和坑在哪 |

2. 跑一遍检查：

```powershell
cd site
python tools/check_links.py
python tools/build_offline.py
```

3. 提交 PR。审核就看三件事：**是不是官方域名**、`dl` 能不能打开、`note` 有没有瞎写。

## 收录底线

- ✅ 官网、官方发布页、GitHub/Gitee 的 releases、微软官方下载页
- ❌ 下载站转载页、网盘、带推广壳的安装包、仿冒域名
- ⚠️ 已知有捆绑历史的软件，`note` 里必须写清安装时要注意什么

## 链接检查怎么读结果

`check_links.py` 把结果分四档：

- `ok`：200–399，可用
- `blocked`：403/429/503，站点存在但拒绝脚本访问，人工点开确认
- `unreachable`：本机 DNS 或连接失败，多为境外站点被网络限制，**不等于失效**
- `dead`：4xx/5xx，真的失效了，要改

每天 22:00（UTC）由 `.github/workflows/link-check.yml` 自动跑一次。

## 每日版本核查

`.github/workflows/update-catalog.yml` 每天北京时间 05:00 跑一次：

1. `update_versions.py` 查各软件最新版本，写回 `catalog.json`
2. `check_links.py` 巡检全部官方链接
3. `build_offline.py` 重建单文件离线版
4. 有变化才提交（`chore(site): 每日版本核查 YYYY-MM-DD`），没变化不留空提交

**能自动查到版本的，只有 GitHub 托管且有 Release 的项目**（当前 6 个：NanaZip、PowerToys、QuickLook、MPC-HC、Windows Terminal、PowerShell 7）。其余 127 个是官网下载页，页面大多由 JS 渲染，硬抓版本号不如人工可靠，所以脚本只做链接健康检查，不改版本字段。

想给某个网站加自动版本，在它的条目里补两个字段即可：

```json
{ "id": "xxx", "ver_url": "https://example.com/download", "ver_re": "Version\\s+([0-9.]+)" }
```

`ver_url` 抓到的页面用 `ver_re` 提取第一个捕获组，写进 `ver`。

在本机手动跑一次：

```powershell
powershell -ExecutionPolicy Bypass -File site\tools\daily.ps1
```

想让它在本机也每天自动跑，注册一个计划任务（当前用户权限即可，不需要管理员）：

```powershell
schtasks /Create /TN "AsanSoftwareIndex" /SC DAILY /ST 09:00 /TR "powershell -ExecutionPolicy Bypass -WindowStyle Hidden -File D:\mywork\asancleanup\site\tools\daily.ps1"
```

删除：`schtasks /Delete /TN "AsanSoftwareIndex" /F`

本站不会自动下载或安装任何软件，核查只更新"最新版本号"和链接状态。