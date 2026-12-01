# 不切换界面的业务指令

先使用业务指令验证数据与行为；只有布局、点击命中和焦点检查才操作窗口。
业务指令不会为了查询切换聊天、弹出文件选择器或抢占焦点；设置、下载与发送仍会产生正常业务效果。

## 下载

`anim.sample-media-progress <新建 PNG 绝对路径>` 用正式控件采样进度直接从零到完成的九帧，返回任务编号；通过 `job.status` 查询保存结果并查看图片。要求正常动画速度，不修改真实下载或缓存，配合测试群下载验证快速完成的呈现。

| 指令 | 参数 | 结果 |
|---|---|---|
| `downloads.list` | `[all|archives|music|videos|other] [query]` | 当前账号的下载记录、分类、路径、大小、已下载字节及状态，按下载时间倒序。 |
| `downloads.save` | `<peerId> <messageId>` | 沿普通下载入口保存或复用已有文件；要求已关闭路径询问，返回已提交。用 `downloads.location` 查询最终路径、下载中与失败状态。 |
| `downloads.location` | `<peerId> <messageId>` | 校验实际文件，必要时查询同配置内的跨账号共享索引；返回文档编号、路径与大小，不启动下载。 |
| `downloads.start` | `<peerId> <messageId> <destination>` | 向新建的绝对路径保存附件，返回 `jobId`；父目录必须存在，不覆盖已有文件。 |
| `downloads.cancel` | `<peerId> <messageId>` | 取消指定附件的活动下载。 |
| `downloads.delete` | `<peerId> <messageId>` | 沿右键菜单的业务接口将已下载文件移入回收站，保留消息；返回任务编号，用 `job.status` 查询结果。 |

下载记录的 `canDelete` 表示文件存在且没有正在传输。删除失败时保留文件和记录，不退回永久删除；测试只使用临时样本。

列表使用下载页面的同一个数据提供器，类型与关键词取交集；查询不会改变页面筛选或选择状态。
`resolved: false` 表示旧下载记录尚未解析完成，此时空列表不是最终结果。只返回当前账号的记录。
`state` 为 `downloading` 或 `completed`；真实下载进度来自下载管理器，不用文件是否出现来推断完成。

下载页常驻搜索框为 `downloads/search`，用 `control.get/set` 查询和修改。
弹层与侧栏共用共享媒体的画廊页头，`downloads/header` 包含分类标题、数量与搜索框；分类色块 `downloads/typeTiles` 固定在文件列表上方。
色块为 `downloads/type/<all|archives|music|videos|other>`，用 `control.click` 切换，`control.get` 的 `selected` 表示当前分类。
色块右上角数量已应用关键词，过窄时隐藏；标签放不下时整行缩小字号和间距，搜索栏的“下载”标签页可用于验证。
切换分类保留关键词并清除多选。`downloads.list` 仍独立查询业务数据。

下载任务通过 `job.status` 查看最终成功、失败或取消。已有本地内容沿正式保存接口复制，成功后仍登记下载记录。
同一消息另存后列表按最新记录显示，不增加重复行。禁止借此绕过媒体禁止保存的限制。
取消不承诺删除已写入的部分文件，重试应选择新路径。

本地下载样本及进度注入见[模拟模式](simulation.md#补充消息和下载)。

`simulation.download-index <save|reset|lookup> <文件绝对路径>` 仅在独立模拟配置操作固定文档索引：`save` 登记文件，`reset` 执行注销时的账号本地记录重置，`lookup` 沿正式接口查询，支持重启后继续验证。返回 `found`、`matches` 和路径；不请求网络，重置只作用于模拟账号。

## 消息、成员与编号提及

跨账号操作时，消息编号须从目标账号查询，普通群的编号在两个账号下可能不同。先激活目标账号并加载测试群，再返回观察账号。

| 指令 | 参数 | 结果 |
|---|---|---|
| `peer.info` | `<peerId>` | 已知用户或会话资料；不返回手机号、访问密钥。 |
| `chat.members` | `<peerId> [no-username]` | 已缓存的群成员及是否可提及，不批量请求服务器成员列表。 |
| `chat.draft` | `<peerId> [topicRootId]` | 已保存的草稿、回复、转发及暂存状态；话题编号取 `simulation.list` 或 `message.inspect`，尚未保存的文字以控件查询为准。 |
| `message.list` | `<peerId> [limit]` | 当前缓存中的消息，默认 20 条，最多 100 条。 |
| `message.react` | `<peerId> <messageId> <emoji> [--account index]` | 在已授权测试对话沿正式接口切换普通表情回应，返回本地回应状态；服务器确认异步完成，仅真实账号可用。账号下标取 session.list，不切换当前界面。 |
| `message.preview` | `<peerId> <messageId> <on\|off> [--account index]` | 在已授权测试对话沿正式编辑接口开关链接预览，保留正文和实体；仅可编辑的文字消息可用，不切换当前界面。返回任务编号，服务器确认或错误用 job.status 查询。 |
| `message.fetch` | `<peerId> [limit]` | 异步获取指定对话的最近消息；不打开对话，不发送已读回执。 |
| `message.media` | `<peerId> [limit] [offsetId]` | 异步读取文件附件的原始结构：类型、大小、视频属性、缩略图及全部附带文件；不写入本地消息。 |
| `message.media-file` | `<peerId> <messageId> <mime> <destination>` | 异步保存附带文件中第一个指定类型的文件，例如缩略图拼图 `application/x-tgstoryboard`；只请求一次，超过 1 MB 直接拒绝。 |
| `video.cover` | `<peerId> <messageId>` | 与右键“查看视频封面”相同，在媒体查看器中查看上传者设置的封面，没有时查看服务器缩略图；消息需已加载，两者都没有时报错。返回封面来源与缩略图大小。 |
| `media.open` | `<peerId> <messageId>` | 与点击消息里的照片或视频相同，在媒体查看器中打开，可继续左右翻看同一会话的媒体；消息需已加载，没有照片或文件时报错。返回 `photo` 或 `document`。 |
| `media.state` | 空 | 查询当前照片、封面来源、播放、图片与内容区尺寸、缩放、旋转、翻页及保存限制；不修改查看器。 |
| `media.save-image` | `<newAbsolutePath>` | 沿图片查看器的保存接口保存当前已加载图片或视频封面，保留原图片尺寸；目的文件必须不存在，并遵守原消息保存限制。 |
| `media.copy-check` | 空 | 执行图片查看器原生复制，查询复制图片尺寸后恢复原剪贴板；不保留测试复制内容，并遵守原消息复制限制。 |
| `peer.resolve` | `<username>` | 异步按用户名解析公开频道或用户，返回会话编号；不加入、不关注。 |
| `message.inspect` | `<peerId> <messageId>` | 原有消息状态，以及发送者、提及实体、附件名、类型、大小和下载状态。 |
| `message.send-sticker` | `<peerId> <documentId> [--account index]` | 在已授权测试对话沿正式链路发送已加载的贴纸；可指定后台账号，不清除草稿。返回已提交，服务器结果用 `message.list` 查询。 |
| `message.send-file` | `<peerId> <absolutePath> [caption] [--media] [--cover imagePath]` | 后台准备单个文件并沿官方附件发送链路提交，不打开附件预览、不清除草稿；默认按文件发送，`--media` 对应“压缩”；`--cover` 为单个视频指定封面，只支持收藏夹、机器人或频道，并沿原附件准备与上传流程处理。 |
| `message.send-album` | `<peerId> <absolutePath> <absolutePath> [path...]` | 把 2 至 10 个图片或视频沿官方相册发送链路提交，不清除草稿；返回任务编号，须通过 `message.fetch` 核对共同的 `groupId` 和全部消息编号。真实发送仍只限已授权的测试会话。 |
| `mention.resolve` | `<userId>` | 与编号提及弹窗共用解析逻辑，返回异步任务，不插入输入框。 |
| `mention.send` | `<peerId> <userId> <displayText> <followingText>` | 通过当前账号解析目标，构造真实提及标签并沿官方发送链路提交。 |

提及保留原有约束：编号必须有效，仅复用当前账号已知资料或已有消息上下文，不猜测访问参数。
`peer.info` 还返回普通认证、官方资源、支持者和表情状态的标记，用于区分徽标来源。
`cache.badges` 返回徽标名单的 `restoredFromCache`、`refreshing` 和各类数量；只查询状态，不请求网络。

无用户名成员可先用 `chat.members <peerId> no-username` 查询；缓存不足时可查看已授权对话中的消息发送者，再用 `peer.info` 核对。

发送任务的 `state: submitted` 只表示已交给官方发送链路，不等于服务器确认。
随后使用 `message.fetch` 检查服务器返回的正文、消息编号和提及实体，才能确认发送结果。
实体的 `offset`、`length` 采用 UTF-16；编号提及只返回 `userId` 和 `accountId`，不返回访问密钥。
真实发送只限用户已经明确授权的测试对话与自建素材，不因新增指令自动扩大授权范围。

`chat.draft` 的 `stash` 为空表示没有暂存，否则返回文字、回复编号、转发数量与选项、附件数量及富文本状态。
`action.run stash-message` 沿原生快捷键暂存或恢复当前输入；验证时只在模拟模式操作，不触发发送。

## 媒体编辑器

`editor.open <peerId> <msgId>` 对图片消息发出与查看器绘图按钮相同的请求，在当前窗口打开编辑器。
`editor.state` 仅在独立模拟配置中查询当前图片编辑器的裁剪框、图层数量、音轨长度、裁剪起止、音量和选中状态。
切到画笔工具后，`editor.add-file <path>` 沿正式媒体粘贴链路添加本地图片、视频或音轨，不使用系统剪贴板。
添加是异步操作，返回 `submitted` 后通过 `editor.state` 或界面确认实际结果；文件不受支持时仍由编辑器显示原有错误。
裁剪、音量和删除通过原有控件操作，查询命令本身不修改编辑内容。
`editor.video-state` 查询可见视频时间线的裁剪起止、封面、播放位置与缩放；时间单位均为毫秒。

## 故事编辑与草稿

`stories.open-file <path>` 在当前已登录账号中打开本地图片或视频的故事编辑器。
`stories.open-draft <id>` 恢复该账号已有的本地故事草稿；两者保留正式发布权限检查，需要联网，返回 `requested` 后通过控件与截图确认实际打开。
`stories.drafts` 返回本地草稿编号、说明文字、素材是否存在、图层数量、裁剪与音轨状态；查询不发布故事。

仅在已授权账号操作，先保存原草稿清单。编辑器关闭时使用 Save Draft / Keep Draft 保存，Discard / Delete Draft 丢弃；保存媒体文件按钮不等于保存草稿。
验收结束后只删除本次创建的草稿，保留原有草稿；发布故事需要单独的业务授权。

## 设置迁移与播放

- `settings.export <newAbsolutePath> <all|official|custom|account>`：异步导出指定范围，目标不得已存在。
- `settings.inspect-import <path> <scope>`：读取并验证文件，返回可应用数量、跳过项、缺失路径及重启项，不修改设置。
- `settings.import <path> <scope>`：验证通过后应用，使用 `job.status` 检查 `saved` 与错误；失败不伪称保存成功。
- `player.open <peerId> <messageId>`：播放已加载的音乐、语音或圆视频消息，保留话题上下文；拒绝阅后即焚媒体。发出请求后用 `player.state` 检查真实播放进度。
- `player.control <play|pause|toggle|stop> [song|voice]`：直接控制已有活动媒体；没有当前媒体时报错，不自动选择历史文件。

设置迁移共用正式功能的导出、校验及保存代码。导入以指令执行时的账号为目标，异步期间账号销毁则失败。
播放控制只验证业务动作，不代表空格键、输入法或焦点行为已通过验证。

`settings.verify-serialization` 仅在独立模拟配置中执行，用局部设置对象验证正式二进制序列化与解析，
不读写账号文件、不修改当前设置。覆盖旧 Qt 5 编号、`7003001` 歧义版本、词典方案优先、稳定语言代码优先、
损坏尾部保留主体、非空下载目录保存后重载，以及空输入和主体截断被拒绝且局部默认值不变。
另覆盖旧账号格式的词典编号迁移、歧义版本、截断不应用，以及应用和账号设置分别保存后重载。
账号格式没有稳定语言尾部；校验向账号解析器传入局部应用设置，当前账号格式重载须保留这些应用设置。
返回总 `passed` 和逐项 `actual`、`expected`、`roundTrip` 或 `unchanged`，任一不符即失败。
先 `app.start --no-focus --profile settings-check + simulation.enter`，再执行命令；已有实例先按运行控制指南正常退出。
JSON 导入导出不经过二进制解析，不能替代这项验收。

`player.state` 另返回文件总字节数 `fileSize`、已取得的独立流式分块字节数 `cachedBytes`、完整流缓存 `fullInCache`、本地文件 `hasLocalFile`，以及普通下载的 `downloading`、`downloadedBytes`。流式分块包含从缓存读取的部分，跳转播放位置不会把跳过的内容计入进度；完整缓存不等于已经保存文件。
`speed` 是保存的倍速，`effectiveSpeed` 直接读取当前播放流的实际倍速，无播放流时为 `null`；长按与横拖期间用后者核对临时值，松开或播放器窗口失焦后应恢复保存值。

## Mini App 代理

`webview.proxy [http(s)://网址|close]` 在 Windows 查询 Mini App 的本机代理入口、当前模式、连接计数、最近路由和活动隧道的待读写字节；不返回认证信息。
独立 profile 中传网址会用正式 WebView2 和同一代理适配打开验证页面，再次传网址复用浏览器，`close` 关闭页面。
返回 `page.loading` 只表示加载中；必须等 `page.loaded` 为 true，并核对 `page.content` 的网址、标题与实际 `lastRoute`。
用 `settings.set proxy.*` 切换系统、HTTP、SOCKS5 和禁用模式后观察 `generation` 与新连接；显式 HTTP / SOCKS5 代理故障不得出现直连路由。
MTProto / Web 代理不能承载普通网页，该模式下浏览器沿系统网络设置处理。
系统代理按目标主机和端口查询，支持系统绕过列表；SOCKS 隧道不提供 URL 路径，依赖具体路径的 PAC 规则不适用。
验证结束关闭页面、恢复临时代理设置并退出本次启动的独立实例。

## 异步任务

返回 `jobId` 后通过 `job.status <id>` 查询 `running`、`succeeded` 或 `failed`。
完成的任务可用 `job.forget <id>` 清理查询记录。任务只存在当前进程，重启后失效。
不要把指令被接收、文件出现或界面变化当作异步任务完成。

## 收藏缓存样本

message.cache-sample 仅向当前真实账号的收藏发送，需事先取得用户授权。
类型为 poll、contact（虚构联系人）、location（零点坐标）；voice|round <文件绝对路径> <时长毫秒>；
album <图片一绝对路径> <图片二绝对路径>；document <来源对话编号> <来源消息编号>；
custom-emoji <文档编号> <表情文字>。样本沿官方发送接口，返回提交后仍需核对服务器确认。
reply <收藏消息编号> 发送固定文字回复；poll-media <收藏图片消息编号> <收藏文件消息编号> 发送带题图、选项附件和解析附件的测验投票。
sticker <已加载文档编号> 复用官方贴纸发送接口，仅发往当前账号收藏。
message.cache-vote <收藏消息编号> <答案下标> 沿正式投票接口，后续核对投票结果及离线恢复。
message.cache-play <收藏消息编号> 沿正式播放器播放语音、圆视频或音乐；提交后通过 player.state 连续核对位置，不能仅凭提交认定播放成功。

## 收藏缓存状态

message.cache-state <收藏消息编号>... 查询类型、投票、反应、媒体、会员状态及反应是否正在发送，不导出正文。
message.cache-react <收藏消息编号> <普通表情> 复用正式反应接口，需用户事先授权；收藏反应标签要求会员。
反应内存状态不代表服务器确认；调试日志记录服务器成功或拒绝及错误类型，未获确认不能算缓存验收通过。
