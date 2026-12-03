# 会话与消息

## 离线缓存

- `cache.memory-stats`：查询历史协议缓存的常驻会话数、消息数、协议字节数、淘汰次数、磁盘读取次数及限制；`messageBytes` 为序列化大小，不是进程堆内存。正在使用、读取或保存的条目受保护，可暂时超过预算；闲置项每 15 秒检查，超过 2 分钟可释放，磁盘缓存保留。

- `cache.state [peerId]`：查询恢复的会话数、缓存命中次数、当前分组、连接状态；指定会话时附带已显示消息范围。
- 其中 `history` 还返回 `inboxReadTillKnown`、`inboxReadTillId`、`outboxReadTillId`、`unreadCountKnown` 和 `unreadCount`。已读编号表示本地已知的接收/发送阅读进度；接收进度和未读数需结合对应的 `Known` 字段判断。
- `cache.layout <peerId>`：只查询旧、新聊天视图的可见消息编号、纵坐标、尺寸、媒体尺寸、气泡区域 `bubble`（消息内 x、y、宽、高）、出现透明度 `opacity`（0 至 1）、入场进度 `revealProgress`、位移 `revealShift`、实际纵坐标 `visualY`、贴纸当前帧及总帧数 `stickerFrame` / `stickerFrames`（未加载为 -1）、滚动位置、首屏及缓存刷新覆盖动画；不触发排版、重绘或联网。时间为进程单调毫秒，纵坐标相对滚动区，底部可能被悬浮输入区遮挡；隐藏的相册子项不计入。
- 每行的 `date` 与 `viewDate` 分别为消息模型和当前视图的 Unix 日期；`dateBadge` 为日期分隔文本，无分隔时为空，`attachedToPrevious` 表示与前一气泡连缀。用于核对发送确认后已有气泡的时间与跨日分隔是否同步。已存在的加密会话也支持按内部 `peerId` 查询，不要求服务器 peer 资料。
- 新列表另返回纯换位偏移 `reorderShift`，它已计入 `revealShift` 和 `visualY`；`visualHitId` 是气泡中心按实际绘制位置命中的消息编号，无气泡时用整行中心。交叉遮挡时可能命中后绘制的另一条消息，旧视图为 0。
- 新列表的 `animationEvents` 保留最近 256 个切片、滚动、入场启动、取消与缓存淡出事件，包含进程单调时间和滚动区域；只用于定位动画状态变化。
- `senderId`、`outLayout`、`rightLayout` 分别返回发送者及实际气泡方向；新列表的 `highlightOpacity` 和 `highlightRange` 返回当前定位高亮透明度与文字范围。
- `messageDataHits` 表示引用原文等单条消息从缓存恢复的次数；`rendered` 记录会话列表首次与最近一次实际绘制的标签和行数。
- `preloadedPeers` 是已预加载首屏的会话；`preloadQueued`、`preloadActive`、`preloadCacheHits`、`preloadNetworkRequests`、`preloadCancellations` 可验证未点击前的后台加载与取消。
- 普通会话只预加载当前可见的最多 10 个，启动后延迟调度；先异步读取缓存，后台网络串行，前台历史请求和删除更新优先。话题及收藏来源继续按各自范围加载。
- `tabs` 和 `archiveRows` 返回标签列表和归档的缓存行数；指定会话时，`latestSliceMessages`、`latestSliceTotal`、`latestSliceSkippedAfter` 核对新历史视图的最新切片，不导出正文。
- 当前新聊天视图可见时，`view` 返回实际列表是否为空、可见范围首尾消息编号、滚动坐标及底部加载边界；坐标落在列表留白时编号为 0，切片指标本身不代表界面已显示。
- `cache.read <peerId> [offsetId] [addOffset] [limit]`：只查询缓存，返回任务编号；用 `job.status` 获取消息编号和内容摘要，不导出消息正文。
- `cache.flush`：安排保存缓存，返回不代表磁盘写入已完成；正常退出会等待存储完成。
- `cache.trace-history <peerId|off>`：跟踪当前账号指定会话的读写、查询参数与旧/新视图网络交付；只保留最近 120 条编号和数量，不含正文。切换目标清空旧事件，重启后关闭。
- `cache.history-info <peerId> [topicRootId sublistPeer]`：异步返回实际连续区间、区间内数量、当前及缓存顶部、临时摘要编号和诊断事件；用 `job.status` 读取结果，不建立聊天视图或发送网络请求。
- `cache.special-stickers`：按需加载六类骰子及两类礼物贴纸的官方名单，返回本地缓存和实际映射；没有交易或发送。联网首次返回可能仍在加载，离线模式只恢复本地名单。
- `cache.sticker-pack <shortName> [--open]`：查询完整贴纸包缓存，未命中时联网获取，离线只查询本地；返回任务编号。`--open` 沿原生包预览入口打开，不安装或发送。
- `cache.custom-emoji <documentId>`：查询完整自定义表情资料缓存，未命中时联网获取，离线只查询本地；任务结果的 `cached` 代表协议资料解析通过，与动画文件是否存在分开检查。
- `cache.media-info <peerId> <messageId> [reply|attached|solution|answer:N]`：查询消息附件、首个自定义表情或单个普通表情的动画映射、内存字节、加载状态及文件和缩略图的实际磁盘缓存字节与摘要；返回任务编号后用 `job.status` 阅读，不导出正文。可选参数查询回复附件、投票题图、解析附件或从零开始的选项附件。骰子查询会调用原有名单加载入口，验证离线缓存时须使用 `--offline`。

验证离线重启时，先联网浏览需要测试的会话，再运行 `app.restart --offline --background`。
核对 `app.info.offline`、`cache.state` 和截图；用不带 `--offline` 的重启恢复联网。

本地模拟身份、固定场景和消息注入统一见[模拟模式](simulation.md)。

## `notification.test [text] [--peer <userId>]`

让模拟用户发一条消息，触发真实的通知链路。模拟模式的对话没有服务端下发的通知设置，
通知会被判为“未知”而跳过；本指令先在本地把该用户与用户默认设置标记为已知、未静音，
再走 `simulation.message`。`--peer` 缺省为模拟用户 `830000001`，`text` 缺省为 `Debug 通知测试`。

- 需要模拟模式；应用自带通知可在独立配置中验证，原生通知需使用默认配置。
- 走 Windows 系统通知先 `settings.set core.nativeNotifications true`；设为 `false` 则用应用自带通知。
- Windows 开启时注册当前构建的通知身份；关闭时清理通知并取消注册，普通退出保留注册。
- 通知设置页的“重置通知注册”会关闭原生通知，并清理同一构建类型的旧路径登记；正式版、开发版互不影响。
- 该对话正打开且窗口在前台时，消息会立刻变成已读而不再通知，验证时打开别的对话或让窗口失焦。

## `notification.hover <on|off>`

给所有自绘通知窗口发合成的进入／离开事件，模拟鼠标悬停，不移动真实光标。`on` 之后右下角的回复文字按钮和右上角的关闭按钮淡入，
`off` 恢复；配合 `screenshot.take --notification` 检查悬停态。悬停期间通知不会自动消失。

## `notification.click <open|reply|close>`

给所有自绘通知投递合成点击（按真实的进入、按下、抬起事件），`open` 点击通知打开对应对话，`reply` 展开回复输入框，
`close` 关闭该通知。先用 `notification.hover on` 显示按钮；展开回复后仍可关闭通知，隐藏或不可回复时拒绝点击回复按钮。

## `notification.native-activate <arguments> [replyText]`

仅 Windows 开发版可用，必须先启用原生通知。把通知的激活参数送进正式激活队列，复用账号解析、回复、已读及重启后的草稿恢复。
参数取实际系统通知的 `launch` 或动作参数；返回 `submitted` 只代表入队，须查询消息、草稿及当前账号确认最终结果。

## `chat.list [filter]`

列出当前账号已加载对话的 peerId 与名称，`filter` 为名称子串、忽略大小写。
`message.send` / `chat.open` 的 peerId 均以本指令输出为准。

peerId 是内部 64 位标识（高位带类型掩码，不是客户端里的 -100 拼接格式），
原样传入即可。结果覆盖已加载的对话；其它对话先打开再查询。

## `message.send <peerId> <text|--file path>`

可加 `--account <index>` 指定 `session.list` 中的账号下标，保持当前界面不变，用于另一账号从测试群发来消息。

真实发送文本消息，走官方发送链路（`session->api().sendMessage`），发送侧钩子
（如 auto_space）均生效。需要已登录的真实会话。
仅向自己掌控的测试对话发送，避免打扰真实联系人。

- `--file` 按 UTF-8 发送文件原文，保留换行与引号；相对路径从 CLI 当前目录解析。
- 返回只表示请求已提交，服务器确认是异步的，验证效果稍等片刻再 `screenshot.take`。
- 不清除目标对话的草稿，不影响输入框。

`message.send-formatted <peerId> <quote|collapsed-quote|code> <textFile>` 将 UTF-8 文件全文标记为引用、折叠引用或代码，沿正式发送链路提交，保留草稿；用 `message.fetch` 核对服务器确认的正文和实体。
`message.forward <sourcePeerId> <messageId> <destinationPeerId>` 沿正式接口转发已加载且允许转发的消息，保留草稿；源和目标仍限定为用户授权的测试对话。
`message.forward-reply <sourcePeerId> <messageId> <destinationPeerId> <text|--file path>` 复用正式“转发后回复”流程，仅接受当前真实账号已加载且允许转发的单条消息；回复必须为非空文字，文件严格按 UTF-8 阅读。付费目的地直接拒绝，保留目标对话原有文字和转发草稿。返回 `state: submitted` 后，用 `message.fetch` 和 `job.status` 核对两条服务器消息以及回复的 `replyToId`，不把提交当作发送成功。

`message.list` / `message.fetch` 的每条消息另有 `date`、`unread`、`sending`、`failed`，分别为本地模型的 Unix 发送日期、未读、发送中、发送失败状态；查询不发送已读。`date` 也由 `message.inspect` 返回；服务器原始日期应另外对照回执，避免把本地值当作服务器证据。

`saved.state <sourcePeerId>` 返回该来源的收藏计数；未知时发起正式加载，返回 `count: null`，稍后再查询。

## `message.delete <peerId> <messageId>... [--account <index>] [--revoke]`

`message.edit <peerId> <messageId> <text> [--account <index>]` 沿正式编辑接口修改已授权测试对话中的纯文本，保留原有草稿和网页预览设置。要求消息已加载、可编辑且新文字非空；返回任务编号，用 `job.status` 和接收账号的消息核对结果。


在已授权测试对话中删除指定消息，复用正式的 `Data::Histories::deleteMessages` 路径。
`--account` 取 `session.list` 中的账号下标，保持当前界面和账号设置不变。
所有消息必须已经加载、属于指定对话且允许删除；任一项校验失败时整批不提交，重复编号只处理一次。

- `--revoke` 请求为双方删除，普通私聊和基础群逐条检查撤回权限；超级群和频道沿官方行为为所有人删除。
- 返回 `state: submitted`、`accountUserId`、`peerId`、`ids` 和 `revoke`，只表示正式删除流程已提交，不能据此认定服务端删除成功。
- 核对实际结果时检查目标账号的消息、持久缓存和留档，再正常重启复查；对方删除的测试用另一账号下标执行。留档查询只读取当前账号，必要时先用 `session.activate` 切换查询账号。

## `chat.open [peerId] [msgId] [--new-window]`

打开指定对话并清空导航栈；参数取 `chat.list` 输出的 peerId，缺省 self（Saved Messages）。配合 `screenshot.take` 做 UI 观测，
免去找列表项点击的不稳定。`msgId` 定位到指定消息，支持服务端编号和加密消息的本地编号，缺省为对话末尾；目标尚未加载时走首次加载流程。
加 `--new-window` 通过正式入口打开独立聊天窗口；用 `control.list --all` 查询顶层窗口序号，再用 `control.window #序号` 选择调试目标。

## `chat.preview <peerId>` / `chat.calendar <peerId>`

`chat.preview` 沿原生预览资格检查打开浮层，返回 `shown`；不支持预览的加密对话返回 `false`。
`chat.calendar` 沿消息日期浮标的入口打开日历；普通聊天加载媒体缩略图，加密对话仅使用本地日期跳转。
两者均使用当前账号已加载的对话编号，不发送消息。

## `chat.media <peerId> <photo|video|file|music|link|gif|voice> [--side]`

直接打开对话资料里的共享媒体分类，免去先开资料页再点入口。默认以弹层打开；`--side` 在窗口够宽时放进第三栏侧栏，
窗口不够宽时仍为弹层。收藏夹、收藏来源、回复会话与普通对话的照片、文件等分类统一使用画廊布局；投票使用独立消息列表。

## `chat.search-state`

查询当前可见聊天的内嵌搜索状态：查询文字、发送者、类型、标签数、话题编号、选中消息和结果序号、列表展开与滚动位置、已加载数量及搜索完成状态。
未打开搜索时返回 `shown: false`；支持普通聊天、新版聊天视图与置顶消息页，不会重新搜索或定位消息。
结果序号 `currentIndex` 从 0 开始，`-1` 表示尚未选中；列表滚动区可用 `control.scroll chatBar.search.scroll` 操作。

`chat.pinned <peerId>` 打开该对话的置顶消息页，保留返回路径，不修改置顶状态。
`chat.admin-log <peerId>` 打开频道或超级群组的管理日志，按当前账号的管理权限加载，不修改群配置。

## `chat.profile <peerId> [--side]`

直接打开对话资料页。默认以弹层打开，单栏窗口为主页面；`--side` 在窗口够宽时放进第三栏侧栏，
窗口不够宽时仍为弹层。

## `chat.folder [id|all]`

聊天分组的本地匹配另用 `chat-filter.*` 查询和操作：

- `chat-filter.list` 返回编号、标题、类型条件、显式包含／排除、本地规则和实际行数。
- `chat-filter.rules <id> [<include> <exclude>]` 查询或修改本地规则，空字符串清空对应方向；按账号存进已有加密设置。
- `chat-filter.check <id> <peerId>` 返回规则命中、最终 `contains`、实际 `inChatList`、最新消息编号和时间。
- `chat-filter.save <JSON>` 沿官方接口创建或更新测试分组，字段为 `id`（0 或省略时分配）、`title`、`flags`（0 至 255）、`always`／`never`（已加载会话编号数组）、`include`／`exclude`（规则字符串）。
- `chat-filter.remove <id>` 沿官方接口删除测试分组；save／remove 返回任务编号，用 `job.status` 核对服务器成功后再验收。
- `chat-filter.edit <id>` 打开原生编辑弹窗；`chat-filter.reload` 发起官方重新加载，随后用 list／check 核对规则和成员。

真实账号的 save／remove 只用于已授权的测试分组，验证后删除临时分组，恢复原规则和选中标签。


不带参数时列出聊天文件夹的编号、名称和当前选中项；带编号切换到该文件夹，`all` 切换到全部聊天。

## `chat.open-archive`

直接打开归档文件夹，不走抽屉入口。用于单独观测归档页本身（列表渲染、留档消息），
抽屉入口的行为另有 `menu.archiveChats` 可点。

## `chat.history-stats <msgId>... [--peer <peerId>]`

查询指定消息是否存在、是否为自己发送、是否隐藏及是否有主视图，默认查询收藏夹。
`--peer` 使用 `chat.list` 或 `simulation.list` 返回的对话编号；`mediaSize` 返回主视图媒体的实际布局宽高，无媒体时为空。
`copyText` 是右键“复制文本”写入剪贴板的纯文本，`richPageText` 是富消息主视图排版后的全文，无主视图时为空；核对复制结果不必读写系统剪贴板。

模拟模式中的群菜单“删除自己所有消息”会显示 5 秒撤销倒计时，到期只删除本地自己的消息。
可在倒计时前后用本指令核对，其他成员消息保留，不会发送删除请求。

## 该用哪个

| 目标 | 用 |
|---|---|
| 看界面、改设置、验证 Debug 入口 | `simulation.enter` |
| 发文本验证发送链路 | `chat.list` 定位 + `message.send` |

## 默认背景验证

`theme.reset-background` 重置当前主题的默认背景，返回 `themePath`、`isPattern`、`intensity`、`imageWidth` 和 `imageHeight`，用于核对截图中的背景是否加载正确。


## 媒体缓存管理

- `cache.media-stats`：异步查询当前账号分类容量、未归属容量与各聊天大小；结果通过 `job.status` 查询，`decodedPhotos` 为清晰原图的内存缓存大小和数量，每个账号上限 32 MiB。
- `cache.media-clear <all|类别[,类别...]> [peerId]`：异步清理本机缓存；类别为 `images`、`stickers`、`documents`、`avatars`、`other`、`messages`，`all` 只包含媒体。
- `cache.media-retention <private|groups|channels|stories> [days]`：查询或保存分类型保留天数，可选 0、1、2、7、30；0 表示永久。

媒体与消息分别选择。清理不删除云端消息、消息留档或手动保存文件；其它聊天仍引用的共享媒体保留。
清理期间不能重复提交，实际完成与释放容量以异步结果为准。
