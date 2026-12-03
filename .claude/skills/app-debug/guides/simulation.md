# 模拟模式

`simulation.secret [1..2000]` 在独立模拟配置中创建并打开加密对话样本，默认 120 条已读消息；只改内存，不握手、不发送。返回对话编号和首尾本地消息编号，可用于验证消息定位。
`simulation.secret date <peerId> <messageId> <unix>` 沿 `updateLocalState` 更新样本日期并置为无 TTL 的已读状态；用 `cache.layout` 对照已有气泡的 `date`、`viewDate` 和日期分隔，重启模拟会话恢复。
`simulation.cache-chats <0..10000>` 给已打开的缓存管理页注入本地统计样本，返回更新耗时和控件数量；关闭页面恢复，不写入实际缓存。
`simulation.cache-usage <图片> <贴纸> <文档> <头像> <其它> <消息>` 注入六类占用字节数，每类范围为 0 至 1 PiB；仅允许独立模拟配置，复用正式统计更新流程，不清理或写入实际缓存。
`simulation.cache-files <1..50000> <会话数 1..5000> [shared]` 在独立模拟配置写入真实缓存文件，交替归入图片和文档，覆盖普通与大文件缓存；每个文件 128 字节，会话数不得超过文件数。返回异步任务，用 `job.status` 等待写入完成，再用 `cache.media-stats` 和 `cache.media-clear` 验证；`shared` 将每个文件同时归属模拟收藏夹。样本只清理独立配置，结束后恢复原开发配置。
`simulation.stars <0..1000000000000>` 更新模拟账号的星星余额，复用正式余额通知，供余额卡片与布局验证；仅允许独立模拟配置，不写入真实账号。

## 进入和操作

仅开发版提供。登录页点击“模拟模式”或执行 `simulation.enter [userId]`，默认用户编号 `999999999`，带会员身份。
进入时自动构造 30 个会话、15 个话题和 3 个收藏来源，无需下载素材。
固定场景按原生会话标签分类；使用 `simulation.open` 定位，使用 `simulation.trigger` 触发临时提示。

```text
app.start --no-focus --profile simulation + simulation.enter
simulation.list
simulation.open group + screenshot.take
```

`app.info` 的 `simulationMode: true` 确认身份。已有真实会话时拒绝进入；已在模拟模式中再次调用保持现场。
重启后身份和场景消息消失，重新进入即可重建。设置和草稿仍保存在独立配置中；模拟编辑、删除不写入消息留档。
后台授权请求不能成功，因此模拟模式用于本地数据、控件和布局验证；联网业务使用已授权的测试账号。

## 固定场景

`simulation.compose-ai [on|off]` 查询或注入本地 AI 样式，供输入区按钮与提示气泡验证；仅限独立模拟配置。
`on` 重置 AI 与发送为文件提示的关闭记录；输入至少 10 个字符后显示 AI 按钮，超过消息长度上限后显示发送为文件按钮。样式只存内存，重启恢复；验证时不点击 AI 处理或发送按钮。

`simulation.widget [show|state|log|reset|verify|load <htmlPath>]` 在独立模拟配置中展示 HTML 饮水卡片。
`show` 在内联机器人对话创建本地消息并打开；按钮可增加或撤回杯数、更新进度条、展开小贴士，重复打开保留当前交互状态。
`reset` 重新生成卡片；样本不发送消息、不请求机器人，状态随模拟会话销毁。
`state` 查询实际运行状态、载入结果、内容高度和交互可用性；`log` 在运行时返回异步任务编号，用 `job.status` 查看诊断结果，其他状态直接返回现有日志。
`load <htmlPath>` 读取 1 字节至 1 MiB 的本地 HTML，替换当前样本并沿正式小组件流程加载；只在独立模拟配置可用，测试 HTML 放在任务附件目录。
`verify` 在已创建样本上调用正式图像、绘制与存储接口，返回异步任务；用 `job.status` 核对每项 `passed` 和测量结果。
覆盖有效与非法 PNG 位深、分组放大上限、单次及同帧累计彩色字形预算、local/session 存储 4096 字节接受与 4097 字节拒绝；结束时恢复原存储值。
验证前等待样本加载完成，期间不操作卡片；该入口不加载官方测试源码或测试运行器。

```text
app.start --no-focus --profile upstream-741 + simulation.enter + simulation.widget show
simulation.widget state + screenshot.take
```

截图前等待 `runtime` 为 `live`、`loaded` 与 `hasContent` 为 `true`。按钮通过聊天列表内的 `control.mouse` 或 `control.pointer` 操作，
配合截图核对计数、进度和展开高度；卡片是消息自绘内容，不会出现在 Qt 控件树中。

原生会话分组按私聊、群组、频道、机器人、话题、收藏夹、归档排列，尊重“隐藏全部对话”设置。
`simulation.list` 返回每项的 `key`、`name`、`category`、`categoryName`、`features` 和 `peerId`。
进入后还返回 `state`，查询实际未读、静音、归档、置顶、草稿、最新消息是否发送中、分类归属、话题状态及收藏来源数量。
编号供 `message.list/inspect`、`chat.draft` 等查询使用，不手写内部会话编号。

| 分类 | 键名 | 内容 |
|---|---|---|
| 私聊 | `private` | 对话置顶、普通、引用、已编辑、已删除、一天自动删除、禁止转发、已读、富文本与链接 |
| 私聊 | `draft` | 未读、静音、多行草稿 |
| 私聊 | `contact` | 陌生人的添加和屏蔽提示 |
| 私聊 | `blocked` | 已屏蔽用户的底部动作 |
| 私聊 | `deleted-account` | 已注销账号 |
| 私聊 | `business` | 商业机器人管理提示 |
| 私聊 | `paid` | 付费消息提示 |
| 私聊 | `sending` | 停在发送中的文字和图片，气泡、图片角标与对话列表显示时钟 |
| 群组 | `group` | 讨论、置顶和消息状态，图片、相册、文件、联系人、投票、静态贴纸；已编辑和转发消息带本地表情回应，可检查菜单分隔线 |
| 群组 | `restricted` | 发送限制 |
| 群组 | `requests` | 管理权限、加入申请、置顶和视频聊天管理菜单 |
| 群组 | `slow` | 慢速模式；每次打开刷新倒计时 |
| 群组 | `protected-group` | 内容保护和置顶 |
| 群组 | `send-as` | 本人与频道两种发送身份，默认选中频道，可通过输入框按钮在本地切换 |
| 群组 | `voice-restricted` | 只禁止语音和视频消息，附件菜单的录制项置灰 |
| 频道 | `channel` | 公告、置顶、浏览次数、通知按钮，最新帖子停在发送中 |
| 频道 | `discussion` | 评论入口、关联讨论群和置顶 |
| 频道 | `join` | 未加入频道的加入按钮；对话置顶使其常驻固定列表 |
| 频道 | `translate` | 外语消息、翻译与置顶组合 |
| 频道 | `protected-channel` | 内容保护 |
| 频道 | `community-channel` | 关联社区与活动直播，验证通话角标和社区角标切换 |
| 机器人 | `bot` | 启动按钮；每次打开恢复启动参数 |
| 机器人 | `keyboard` | 回复键盘和 `/help` 命令补全 |
| 机器人 | `inline-bot` | 消息内联按钮 |
| 机器人 | `sponsored` | 本地广告样本 |
| 话题 | `topic` | 常规与置顶、未读与草稿、已关闭三个真实话题 |
| 话题 | `topic-tabs` | 标签布局论坛：常规话题与 11 个话题，每个话题 40 条消息可滚动，含多种颜色、超长标题、置顶、未读、已关闭、法语话题，以及管理权限、加入申请和翻译提示 |
| 收藏夹 | `saved` | 本人、私聊、频道来源，置顶、一小时后的提醒与非音视频内容 |
| 归档 | `archived-private` | 未读私聊 |
| 归档 | `archived-group` | 静音群组 |
| 归档 | `archived-channel` | 置顶频道 |

`simulation.open <key> [--view <view>] [--input keep|empty|reply|edit|forward]` 打开场景。
打开时切换到对应的会话分类，并退出上一场景的归档或话题导航。
默认 `main` 使用主聊天；`topic` 会先在左栏展开话题列表，再打开第一个话题；`topic-tabs` 打开标签论坛的“全部”消息页。
标签论坛的顶栏第二行是话题切换按钮 `topicSwitcher`，点击后展开带搜索的话题面板。

| 视图 | 适用范围 |
|---|---|
| `alternate` | 另一套聊天组件 |
| `scheduled` | 计划消息；`saved` 有 30 条可滚动的提醒样本 |
| `shortcuts` | 快捷回复 `/layout` 的编辑页，18 条可滚动的样本，低于 20 条上限以保留输入框；进入模拟模式时生成，也可从 Telegram Business 页进入 |
| `pinned` | 含置顶消息的场景；`group` 补齐为 22 条本地置顶消息，可验证长列表滚动 |
| `actions` | 有管理权限的 `requests`；注入 40 条本地管理事件，可验证滚动与底部按钮，不修改群配置 |
| `report` | 聊天内的举报选择状态；只显示本地选择界面，确认回调不发送举报 |
| `join-replies` | `group` 的未加入讨论区；注入 20 条本地回复，重新打开普通群视图恢复成员状态 |
| `topic-unread` / `topic-closed` | `topic` 与 `topic-tabs` 的未读或已关闭话题 |
| `topic-general` / `topic-pinned` / `topic-long` / `topic-french` | `topic-tabs` 的常规话题、含置顶的话题、超长标题话题、法语话题 |
| `source-self` / `source-private` / `source-channel` | `saved` 的三个收藏来源 |
| `source-hidden` | 隐藏来源的收藏说明与 20 条本地收藏消息 |

`--input` 只用于私聊和话题的聊天视图：`keep` 保留草稿，`empty` 清空，`reply` 安装回复草稿，`edit` 安装编辑草稿，`forward` 安装隐藏发送者的固定转发草稿。
未读话题只有来信，不能安装编辑草稿；已关闭话题只允许保留状态。
归档分组用于分类浏览；`chat.open-archive` 打开真正的归档列表，返回时点击界面可见的返回按钮。

`send-as` 同时支持 `main` 与 `alternate`，使用 `showSendAsButtonInMessageField` 检查身份按钮的显示、隐藏及输入区占位。
`simulation.list` 中的 `sendAsCount` 和 `sendAsPeerId` 报告可选身份数量与实际选中身份；隐藏按钮应保留后者，切换身份不请求服务器。

## 临时触发

`simulation.trigger [list|key]` 查询清单或触发指定场景，每次调用替换上一组列表提示。
`simulation.clear` 或 `simulation.trigger none` 清除列表提示、恢复固定论坛状态。
提示按钮只显示本地反馈，更新提示不会重启或安装程序。

| 类型 | 键名 |
|---|---|
| 生日、头像 | `birthday-contact`、`birthday-contacts`、`userpic` |
| 会员、星币 | `premium-annual`、`premium-upgrade`、`premium-restore`、`premium-grace`、`credits` |
| 推广、拍卖 | `custom`、`auction`、`auction-outbid` |
| 登录、社区 | `auth`、`auth-multiple`、`community-requests`、`community-add` |
| 搜索 | `search-id`、`search-global`、`search-loading`、`search-posts`、`search-messages` |
| 下载条 | `download`、`download-done` |
| 列表加载 | `more-chats`、`load-more`、`loading` |
| 更新、冻结 | `update`、`frozen` |
| 话题提示 | `forum-requests`、`forum-report`、`forum-unarchive`、`forum-all` |
| 组合提示 | `stack` |
| 自动删除 | `delete-countdown`：在 `private` 插入 15 秒后删除的消息，返回编号和到期时间 |

短消息倒计时独立运行，清除列表提示不会取消它。
切换材质、主题、强调色和窗口宽度后可继续查看。非默认材质的列表提示条沿用透明背景，无边框或阴影。

## 补充消息和下载

`simulation.music [path [protected|cancelled|voice|round]]` 仅在独立模拟配置中，用不超过 64 MB 的本地音频作为分块来源，沿正式流式播放器播放；省略参数查询最近样本的缓存、保存路径及分块请求次数。
样本使用本地消息编号并加入对应聊天，使用返回的 `peerId` 和 `messageId` 调用 `chat.open`，可验证下载角标及离线重启后的下载记录。
样本不联网，播放器取得的完整缓存仍走正式文件保存及下载登记；先把 `core.downloadPath` 指向验证附件目录，路径末尾保留 `/`。`protected` 使用内容保护群，`cancelled` 先启动再取消下载。
指定 `voice` 或 `round` 可验证语音和圆视频，文件应分别为有效的音频或圆视频；同类样本进入本地播放列表。

默认注入 90 × 90 预览缩略图，内嵌封面由解码器读取。`player.cover [new-png-path]` 查询可保存的原始尺寸；只有独立模拟配置允许写入新文件，不覆盖已有文件。

`simulation.remove-message <peerId> <messageId>` 销毁指定模拟消息，用于验证弹窗和延迟回调在消息消失后的行为；不发网络请求，不操作真实账号。
`simulation.remove-topic <peerId> <topicRootId>` 仅在独立模拟配置中删除已有话题，复用正式的本地删除流程，不发删除请求；编号从 `simulation.list` 查询。删除后清单跳过该话题，再次打开返回失败，重启模拟模式后恢复样本。
返回标题、`wasActive`（删除前是否正在查看），以及 `before`、`after` 中的 `exists`、`deleted`、`listed` 和 `topicsInList`，用于核对当前话题、其他话题及话题面板打开时的删除行为。
`simulation.archive <peerId> <on|off>` 只在本地把会话移入或移出归档，走正式的列表移入移出流程，用于验证会话列表的增删过渡；不发归档请求。

`simulation.message <text> [--peer <peerId>] [--from <userId>] [--blocked] [--shadow-ban]`
向指定会话插入本地消息，默认收藏夹、自己发送。屏蔽标记须配合 `--from`，自己发送的消息不进入隐藏链。
`--blocked` 配合 `filtersEnabled` 与 `hideFromBlocked`；`--shadow-ban` 配合 `filtersEnabled`。

图片参数：`--sticker <imagePath>` 生成不超过 512 像素的静态贴纸；`--photo <imagePath>` 生成不超过 2048 像素的照片。
`--video <videoPath>` 生成视频消息，首帧作缩略图，播放直接读取该文件，测试期间不要移动或删除。
三者互斥。照片和视频可配合 `--group <positiveId>` 构造相册，同一对话内使用相同编号。
图片只保存在内存中，不上传。`--rich-table` 生成富消息：`text` 作为正文段落，后接一张带表头的两列表格，与图片参数互斥。

文章媒体样本使用 `iv.open-media-sample <图片一> <图片二> <视频>`，仅接受独立模拟配置，返回本地消息编号后打开正式文章预览；包含单项媒体、拼图和幻灯片，图片保存在会话内存中，视频保留原文件路径。`iv.open-file` 只准备本地文字文章，不能用本地图片或视频链接替代此样本入口。

`simulation.download <path> <loading|done>` 将本地文件加入下载管理器；拒绝音视频素材。
`simulation.download-progress <peerId> <messageId> <bytes|done>` 推进模拟进度。
这类事件用于检查下载列表、分类和进度，真实下载验证见[业务指令](business.md)。

`simulation.media-upload <peerId> <messageId> <0..100|done>` 只在独立模拟配置中，给已有图片或文件设置本地上传进度；相册逐项设置。
复用正式媒体进度和布局通知，不创建上传任务；`done` 清除上传状态，恢复样本原来的本地加载状态。配合 `anim.speed` 和截图观察过渡；不能作为真实上传成功的证据。

## 验证入口

`simulation.history-jump` 仅在独立模拟配置中分步构造内存历史缺口，不发送真实消息。
`prepare <1..500>` 保留 80 条旧历史和最新一条摘要，直接返回样本状态与编号，可按编号打开旧消息。
点击置底后用 `deliver <1..500>` 向正式消息索引交付指定数量的尾部历史，可重复交付检验视图是否重建；`incoming` 插入一条实时来信，`state` 查询当前编号。
配合 `cache.layout.animationEvents` 核对切片与入场事件；该样本不触发磁盘缓存刷新，数据由模拟会话持有，重启后消失。

`simulation.message-order` 仅在独立模拟配置分步构造并发消息，固定使用 `group` 场景；不发送或自动确认消息。
先执行 `prepare <我方类型> <对方类型> <before|same|after> [--with caseId] [--date unix] [--receipt full|short] [--confirm-delay seconds]`，类型支持 `text`、`long`、`sticker`、`photo`、`file`，分别为短文字、十二行文字、内存静态贴纸、图片、文本文件。
位置参数控制我方本地时间相对来信早一秒、同秒或晚一秒；我方正式编号始终比来信大。返回 `caseId` 和 `peerId`，用 `chat.open` 打开对应会话并滚到最底部。
`--date` 指定来信的 Unix 秒数，范围为 2 至 1999999999；默认使用当前时间。`--confirm-delay` 指定正式日期相对来信的延迟秒数，范围 0 至 86400，默认 1。
`--receipt` 选择完整消息或简短发送回执，默认 `full`；两者均调用正式发送确认方法。`--date` 与 `--with` 同时出现时，以最后出现的参数为准。

- `local`：创建我方负编号待发送消息。
- `incoming`：插入对方正式编号消息；可以在 `local` 前后调用。
- `confirm`：沿正式确认链路换号并更新历史索引，保证复用同一个消息对象；需要先有 `local`。
- `state`：查询两条消息是否存在、日期、发送状态及临时到正式编号的映射，另含 `confirmedDate`、`receipt`、`chatListDate`；可见视图的日期与日期牌通过 `cache.layout` 对照。

以上四项都可附加 `caseId`，例如 `confirm 1`、`state 2`；省略时操作最近一次准备的样本，兼容单组调用。
可连续 `prepare` 多组再交错插入、确认，已有未确认消息和编号映射会保留到当前模拟会话结束。
`--with <已有编号>` 仅复用该组的来信时间；新组的本地时间仍由 `before|same|after` 决定，消息与素材编号独立生成。

各步骤之间用 `cache.layout <peerId>` 连续采样，按需用 `anim.speed` 放慢。`before` 下先执行 `local`、`incoming`，等入场结束后 `confirm`，
可稳定构造我方从来信上方换到下方的场景；验证同一消息换号后透明度不归零。`same` 下先 `local` 再 `incoming`，可验证来信插到旧气泡前方时位置连续。
验证同一气泡连续改目标时，先准备 A，再准备带 `--with A` 的 B，两组均用 `before`；依次插入 A、B 的我方消息和来信。
等入场结束后确认 A，过渡未结束时再确认 B；B 的我方消息会先被 A 的排序调整带动，再移动到自身确认后的位置。确认时仍保留原消息对象。
不传 `--with` 时，新组基准时间至少比此前最大值晚三秒，便于区分位置变化。重启模拟配置清除样本，验证后恢复动画速度及原开发配置。

`simulation.cache-history-check` 仅在独立模拟配置中运行固定历史缓存检查，先用 `app.start --no-focus --profile cache-history-check + simulation.enter` 进入。
返回异步任务编号，用 `job.status <编号>` 查看完成结果；覆盖摘要删除、未知末条、请求乱序、话题与收藏来源隔离、发送确认、加载中的动态更新与选择保留。
同时覆盖未加载消息的反应、扩展媒体资料、待办追加与完成、开放投票答案增删；扩展媒体使用本地协议样本，不执行交易。
历史内存检查覆盖未保存和写入中保护、闲置回收、磁盘恢复后的编辑删除，以及超出会话数量预算时的淘汰。
主动删除检查覆盖先排队的读取和写入、删除后的磁盘恢复，以及清理或停用缓存时完成回调只执行一次。
发送者筛选检查覆盖主历史、话题、收藏来源及摘要中的缓存消息，验证磁盘加载、跨切片去重、会话隔离和精确删除；查询期间清理目标会话或停用缓存会返回空结果并完成一次。
跨会话检查覆盖清理一个会话期间，另一个会话的主动删除和发送者查询仍准确完成，并验证删除结果已写入磁盘。
消息链接检查覆盖旧末尾缓存缺少定位目标时等待服务器、普通翻页保留命中，以及刷新后可定位目标。
检查沿真实 `ConversationCache` 的读写接口构造有限本地响应，并调用最新请求准备、缓存解析和新消息列表快照；不建立联网视图，不发送消息或清全缓存。
结果只含编号、数量和通过状态，全部 `cases[].pass`、`latestRequestPass` 与总 `pass` 均应为 `true`；任务结束恢复缓存原启用状态，固定样本随模拟会话销毁。
这证明本地缓存和新列表边界；`cache.state` 的 `latestSliceMessages` 仅反映当前列表快照，不能单凭它证明新视图网络入口已执行。

`simulation.chat-folders <single|none|pending>` 仅在独立模拟配置中，从全部对话开始，沿正式加载通知保留首个自定义分组或清空自定义分组。
`pending` 保留已有会话数据并模拟分组尚未返回，用于检查隐藏全部对话后的启动等待状态；再用 `single` 或 `none` 完成加载。
返回加载状态、可见分组数量、当前与默认分组编号；配合 `hideAllChatsFolder` 检查没有标签栏时的启动选择。只改内存，重启模拟模式恢复完整分组。

`simulation.search <fixture-directory>` 在独立模拟配置中注入 6 个联系人、4 条最近搜索、3 个推荐频道及常用、热门应用各 3 个；六类媒体标签各放 3 条本地消息。
目录需包含 `search-video.mp4`、`search-voice.ogg`、`search-music.mp3`，均为 3 秒的本地素材；照片和文档自动生成。先执行再打开搜索，重复调用不重复添加。
全局媒体沿原有列表布局展示并支持按样本文字筛选；最近搜索可能保存到独立配置，其余列表随模拟会话销毁。下载标签另用 `simulation.download` 注入。

`simulation.language <en|zh-hans>` 仅在独立模拟配置中切换内置翻译，经正式语言更新通知刷新界面，返回表情页签的当前译文。
不下载云端语言包，未内置的官方文案仍显示英文。验证结束切回原语言；此指令不用于真实账号的语言设置。

`simulation.stickers <0..9999> [open]` 仅在独立模拟配置中设置热门贴纸徽标计数，首次创建已安装、热门、归档三类本地静态贴纸包。
加 `open` 打开贴纸管理弹窗，控件标识为 `simulation.stickers`；省略时保留当前界面。后续调用更新计数并补回缺失的样本列表项，不重复创建包，适合依次检查 `0`、`9`、`107`、`9999` 的尺寸变化。
包信息可能随原生缓存保存在独立配置中。样本不带未读标记，切页不会自动减少徽标计数；返回值包含实际计数、是否补充样本、是否打开弹窗及三类贴纸包数量。
新建的模拟贴纸包关联 `🙂`，在模拟聊天输入该表情即可验证贴纸联想，不点击贴纸发送。
模拟验证前保存 `core.suggestStickersByEmoji`，临时设为 `false`，只查询已安装贴纸，避免等待无法完成的联网推荐；完成后恢复。

`group`、`channel` 和 `topic-tabs` 含本地正在进行的群通话或频道直播；`simulation.list` 返回 `hasGroupCall`、`canManageGroupCall` 和 `groupCallParticipants`。
配合 `hideGroupCalls` 验证入口即时隐藏和恢复，不点击加入或发起通话。

`simulation.emoji-packs <on|off>` 仅在独立模拟配置中加入或移除三个固定的本地自定义表情包，保留其他表情包。
样本使用独立笑脸素材及自定义表情属性，只加入表情列表；贴纸使用各自的包编号，不与表情或动图共用列表。
样本复用内存中的静态图片，文档使用自定义表情属性并沿原生表情包更新通知刷新；重复执行不会重复添加。
打开 `compose.emoji`，用 `control.set compose.emoji.tabs 0` 切到表情页，再用 `control.list emoji.categories` 定位自绘底栏；通过 `control.mouse` 和 `control.pointer` 检查分类与表情包切换、悬停，状态随模拟会话销毁。

`simulation.wallet [keep|missing|ready|collectibles|layout|onchain|close]` 仅在独立模拟配置中打开或关闭钱包窗口。
`missing` 显示未创建状态，`ready` 注入固定公开地址、余额和交易记录，`collectibles` 另加普通藏品与两种配色的礼物，显示标签页和卡片装饰入口。
`layout` 注入六笔交易：匿名地址收款和转出、域名长金额收款、长姓名联系人转出、失败转出、无地址对方；地址由正式格式化函数生成，返回的 `history` 包含完整地址、方向、金额与失败状态，可核对点击后的复制结果。
`onchain` 注入十种链上礼物记录：购买、上架、下架、改价、发出报价、买方及卖方成交、取消、拒绝和到期。返回的 `onchainAction` 依次为 1 至 10，并包含实际解析的 `priceNano`、`refundNano` 和 `feeNano`；样本覆盖无礼物封面、零金额和零手续费的展示。
固定场景先清空模拟钱包状态，再沿正式响应处理入口注入列表；不安装私钥或提交交易，状态随模拟会话销毁。
打开后用 `control.window simulation.wallet` 选择该窗口，检查结束用 `simulation.wallet close` 关闭并恢复主窗口目标。

`dialog.list` 列出对话框样本的键名与布局类别；`dialog.open <key>` 仅在独立模拟配置中关闭现有图层后无动画打开样本，`dialog.close` 关闭全部图层。
样本覆盖确认、表单、选项、列表、选择器、深色、不可关闭和自绘顶部等布局。公共外壳的控件标识为 `dialog.shell`、`dialog.title` 和 `dialog.close`，
配合 `control.list dialog.` 与截图检查标题、关闭按钮和底部按钮。保存类按钮仍走原有业务路径，模拟模式下联网请求不会成功，不作为业务结果的证据。
新增搜索样本：`giveaway-countries`、`translate-language`、`official-font`、`dictionary`、`peer-lists`、`share`；只用于模拟模式布局与筛选验证，不执行保存或发送。
`story-discard`、`story-delete`、`story-discard-edit` 复用动态编辑器的正式退出确认菜单，分别显示新草稿、已有草稿和不可保存草稿的动作；保存与删除按钮仅关闭模拟背景，不读写草稿或调用发布接口，取消后用 `dialog.close` 退出背景。
`background-preview` 用内置照片壁纸打开背景预览，无需联网即可检查预览中的日期与服务消息。
`peer-qr` 为模拟账号设置固定用户名并打开个人二维码面板；`link-qr` 打开带标题和说明的链接二维码，可检查卡片、按钮与配色。
`settings-layout` 在可缩放弹层中复用设置页的真实行控件，包含长路径、长标题、长说明和短当前值；行标识为 `simulation.settings.download`、`simulation.settings.notifications`、`simulation.settings.language`。
`permissions` 打开模拟慢速群组的原生权限弹窗，赋予本地群主标记；保存只更新模拟群的权限和慢速间隔，不提交请求。滑块及刻度标识为 `permissions.slowmode.slider`、`permissions.slowmode.ticks`，当前值为 `permissions.slowmode.value`。

设置行的宽窄对照先选回主窗口，再调整窗口尺寸，等待布局完成后截图：

```text
control.window main + window.resize 1000 800 + dialog.open settings-layout
screenshot.take + control.list simulation.settings
window.resize 430 800
screenshot.take + control.list settings.row
dialog.open permissions
```

先用 `simulation.list`、`message.list/inspect`、`chat.draft` 核对状态，再截图观察布局。
`message.inspect` 返回实际删除、置顶、引用、话题、评论和 `ttlDestroyAt`；短倒计时到期后再次查询存在状态。
模拟删除和编辑不得新增 `storage.deleted/edits` 记录。留档数据库独立验证使用 `storage.verify-archive`。
固定场景的原生按钮仍保留业务路径，发送、加入、付费等联网动作不能作为本地模拟的成功证据。

## 资料页布局

`simulation.profile <music|combined|channel-only|long|warning|community|hidden|empty> [--side|--stories|--keep]` 仅用于独立模拟配置。
八种场景依次覆盖音乐、音乐与频道、仅频道、无封面长歌名、安全提示、频道所属社区、群组隐藏说明和空内容。
默认打开资料弹层；`--side` 使用侧栏，`--stories` 使用模拟账号的动态资料页，`--keep` 只更新数据并保留当前视图。
音乐、封面、消息和社区均在本地生成，不发送消息、不播放音频；返回实际资料编号、音乐数量、消息编号与提示状态。
音乐列表沿正式数据通知更新，重复调用替换样本；模拟账号名和资料只影响此独立配置，重启模拟模式恢复。
