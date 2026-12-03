"""声明调试命令及其位置参数；帮助不依赖构建和 IPC。"""

import argparse
import base64
from pathlib import Path

BOOLEAN_CHOICES = ("true", "false")

GENERIC_COMMANDS = {
    "webview.proxy": "查询 Windows Mini App 代理路由；独立配置可加载或关闭验证页面：[http(s)://网址|close]，随后查询实际加载结果",
    "message.send-formatted": "向已授权测试对话发送整段引用或代码：<peerId> <quote|collapsed-quote|code> <textFile>；保留草稿",
    "message.forward": "沿正式接口转发已加载的测试消息：<sourcePeerId> <messageId> <destinationPeerId>；保留草稿",
    "saved.state": "查询指定来源的收藏计数，未知时发起加载：<sourcePeerId>",
    "anim.sample-window": "连续采样已绘制的窗口缓冲，不触发重绘：<新 WebP 绝对路径> <x> <y> <width> <height>；返回异步任务",
    "anim.sample-media-progress": "采样正式下载控件从零到完成的连续帧：<新建 PNG 绝对路径>；不修改账号和缓存",
    "anim.check-image-transition": "异步检查图片渐变中途重建的连续性，不改消息或设置",
    "control.wheel": "在应用内部投递滚轮事件：<目标> <角度增量> [pixel] [ctrl]",
    "simulation.profile": "注入并打开资料页八种本地场景：<music|combined|channel-only|long|warning|community|hidden|empty> [--side|--stories|--keep]",
    "simulation.secret": "在独立模拟配置中创建并打开加密对话样本：[1..2000]；date <peerId> <messageId> <unix> 沿本地状态更新接口调整样本日期并置为已读，用于核对已有气泡的时间刷新",
    "simulation.cache-chats": "给已打开的缓存设置页注入本地列表样本：<0..10000>",
    "simulation.cache-usage": "给缓存页注入六类占用字节数：<图片> <贴纸> <文档> <头像> <其它> <消息>",
    "simulation.cache-files": "在独立模拟配置生成真实缓存文件：<1..50000> <会话数 1..5000> [shared]，返回异步任务",
    "simulation.stars": "更新模拟账号星星余额：<0..1000000000000>，不写入真实账号",
    "simulation.compose-ai": "查询或注入本地 AI 样式：[on|off]；on 重置 AI 与发送为文件提示，仅限独立模拟配置",
    "secret.list": "查询指定账号的加密对话、握手状态和密钥核对摘要：<账号用户编号>",
    "secret.messages": "查询加密消息编号、发送状态和正文摘要，不输出正文：<账号用户编号> <加密对话编号>",
    "secret.notification": "查询指定加密消息的通知身份和隐藏选项，不输出正文：<账号用户编号> <加密对话编号> <消息编号>",
    "notification.native-activate": "在 Windows 开发版中复用系统通知激活队列：<激活参数> [回复文字]；异步结果通过消息和草稿查询确认",
    "secret.create": "向明确指定的联系人新建加密对话：<账号用户编号> <目标用户编号>",
    "secret.open": "打开指定账号的加密对话：<账号用户编号> <加密对话编号>",
    "secret.send": "向指定加密对话发送加密文字：<账号用户编号> <加密对话编号> <文字>",
    "secret.reply": "回复指定加密消息：<账号用户编号> <加密对话编号> <消息编号> <文字>",
    "secret.draft": "查询本地加密草稿摘要，或保存草稿：<账号用户编号> <加密对话编号> [<回复消息编号或0> <文字>]；仅传0清空草稿",
    "secret.sample": "只在内存生成并发送专用测试附件，可回复原消息：<账号用户编号> <加密对话编号> <字节数> [回复消息编号]",
    "secret.download": "下载解密指定加密附件，仅返回字节数与摘要：<账号用户编号> <加密对话编号> <消息编号>",
    "secret.pause-upload": "暂停或恢复指定加密附件上传：<账号用户编号> <加密对话编号> <消息编号> <true|false>",
    "secret.read": "明确将指定加密对话已接收消息标为已读：<账号用户编号> <加密对话编号>",
    "secret.read-contents": "明确标记指定收件附件为内容已读：<账号用户编号> <加密对话编号> <消息编号>...；已读附件不会重复发送回执或重启计时",
    "secret.ttl": "设置加密对话阅后即焚时长：<账号用户编号> <加密对话编号> <秒数>",
    "secret.delete": "为双方删除指定加密消息：<账号用户编号> <加密对话编号> <消息编号>",
    "secret.retry": "重试指定加密发送操作：<账号用户编号> <加密对话编号> <消息编号>",
    "secret.clear": "为双方清空指定加密对话：<账号用户编号> <加密对话编号>",
    "secret.end": "结束指定加密对话并保留现有本地历史：<账号用户编号> <加密对话编号>",
    "secret.destroy": "销毁指定加密对话并请求清除双方历史：<账号用户编号> <加密对话编号>",
    'cache.custom-emoji': '查询自定义表情的完整协议资料缓存，未命中时联网获取：<文档编号>；返回异步任务',
    'cache.sticker-pack': '查询完整贴纸包缓存，未缓存时联网获取；可打开原生预览：<短名称> [--open]',
    'cache.special-stickers': '按需加载并查询骰子和礼物贴纸名单的本地缓存与映射，不执行交易；离线模式只恢复本地',
    'message.cache-state': '只查询收藏样本的类型、投票、反应和加载状态：<消息编号>...',
    'message.cache-react': '仅在会员账号收藏切换反应标签：<消息编号> <表情>',
    'message.cache-sample': '仅向当前真实账号的收藏发送缓存验证样本：<poll|poll-media|reply|contact|location|voice|round|album|document|sticker|custom-emoji> [参数]',
    'message.cache-vote': '仅在当前真实账号收藏投票：<消息编号> <答案下标>',
    'message.cache-play': '播放当前真实账号收藏中的语音、圆视频或音乐：<消息编号>，通过 player.state 核对实际播放',
    'simulation.cache-history-check': '在独立模拟配置中验证固定历史缓存边界，返回异步任务；不请求网络或清全缓存',
    'simulation.history-jump': '在独立模拟配置中分步构造内存历史缺口：prepare <新增条数 1..500> 返回样本状态；deliver <尾部条数 1..500> 交付历史，incoming 插入实时来信，state 查询编号',
    'simulation.message-order': '在独立模拟配置分步复现并发消息换号与排序：prepare <text|long|sticker|photo|file> <text|long|sticker|photo|file> <before|same|after> [--with caseId] [--date unix] [--receipt full|short] [--confirm-delay seconds] 返回 caseId；local、incoming、confirm、state 可附 caseId，state 包含正式日期，cache.layout 对照视图日期与日期分隔',
    'theme.editor.open': '在独立模拟配置中打开原生主题创建器',
    'theme.editor.state': '查询当前主题创建器的尺寸、选中颜色和修改状态',
    'theme.editor.select': '选择主题颜色并进入详情：<颜色键名>',
    'theme.editor.set': '在独立模拟配置中编辑主题颜色：<颜色键名> <颜色值或引用键名>',
    'theme.editor.import': '在独立模拟配置中沿正式导入链路载入主题文件：<文件路径>',
    'cache.state': '查询会话缓存、当前分组及连接状态，可附带内存历史范围： [会话编号]',
    'cache.layout': '采集指定会话当前可见消息的编号、布局、滚动位置与覆盖动画，不触发重绘：<会话编号>',
    'cache.read': '只查询持久历史缓存，不请求服务器；返回异步任务与消息编号、摘要：[会话编号] [起始消息编号] [偏移量] [数量]',
    'cache.flush': '安排保存会话列表与已浏览历史缓存，不修改远端数据',
    'cache.memory-stats': '查询历史协议缓存的常驻规模、容量限制、淘汰和磁盘读取次数',
    'message.send-sticker': '在已授权测试对话发送已加载贴纸：<会话编号> <文档编号> [--account 账号下标]；返回已提交，消息结果用 message.list 查询',
    'message.react': '在已授权测试对话切换普通表情回应：<会话编号> <消息编号> <表情> [--account 账号下标]，只表示已提交',
    'message.delete': '在已授权测试对话沿正式路径删除已加载消息：<会话编号> <消息编号>... [--account 账号下标] [--revoke]；返回 submitted 和编号，服务端结果需另行核对',
    'message.preview': '在已授权测试对话编辑链接预览开关，保留正文：<会话编号> <消息编号> <on|off> [--account 账号下标]；异步结果用 job.status 查询',
    'simulation.chat-folders': '在独立模拟配置中加载首个分组、清空分组或等待分组：<single|none|pending>，重启恢复样本',
    'simulation.language': '在独立模拟配置中切换内置翻译，不下载云端语言包：<en|zh-hans>，返回表情页签译文',
    'control.window': '选择控件与截图的目标窗口，不改变系统焦点：[main|窗口标识|#序号]',
    'stories.open-file': '在已授权账号沿正式发布权限检查打开本地故事素材：<路径>，返回 requested 后观察编辑器',
    'stories.open-draft': '在已授权账号沿正式权限检查恢复故事草稿：<id>，返回 requested 后观察编辑器',
    'stories.drafts': '查询当前账号本地故事草稿的编号、说明、图层及裁剪状态',
    'editor.video-state': '查询独立模拟配置中视频时间线的裁剪起止、封面与播放位置',
    'editor.state': '查询独立模拟配置中编辑器的图层数量、音轨裁剪与音量',
    'editor.add-file': '在独立模拟配置中沿编辑器粘贴链路添加本地媒体：<路径>',
    'editor.open': '在独立模拟配置中对图片消息打开绘图编辑器：<peerId> <msgId>',
    'simulation.wallet': '在独立模拟配置中打开钱包及固定公开状态，不安装私钥或提交交易：[keep|missing|ready|collectibles|layout|onchain|close]；layout 覆盖地址与长金额，onchain 覆盖十种链上礼物交易记录',
    'simulation.widget': '在独立模拟配置中展示 HTML 卡片：[show|state|log|reset|verify|load <htmlPath>]；load 限 1 MiB，log 和 verify 返回异步任务',
    'simulation.stickers': '在独立模拟配置中设置热门贴纸徽标计数，首次创建三类本地贴纸包：<0..9999> [open]，open 打开管理弹窗',
    'simulation.search': '为搜索分类注入本地联系人、频道、应用和六类媒体样本：<fixture-directory>',
    'simulation.emoji-packs': '在独立模拟配置中加入或移除三个本地自定义表情包：<on|off>，保留其他表情包',
    'dialog.list': '列出可直接打开的对话框样本及布局类别',
    'dialog.open': '在独立模拟配置中关闭现有图层并无动画打开对话框样本：<键名>',
    'dialog.close': '在独立模拟配置中关闭全部对话框图层',
    'player.control': '直接控制当前播放器，不抢焦点：<play|pause|toggle|stop> [song|voice]',
    'player.open': '播放已加载消息中的音乐、语音或圆视频：<peerId> <messageId>，不切换聊天',
    'player.cover': '查询当前音乐可保存的原始封面尺寸，独立模拟配置可保存：[新 PNG 路径]',
    'simulation.music': '用本地音频模拟远端分块播放并查询状态：[路径 [protected|cancelled|voice|round]]',
    'downloads.list': '查询真实下载列表及分类与搜索交集：[all|archives|music|videos|other] [关键词]',
    'downloads.save': '沿普通下载入口保存或复用文件：<会话编号> <消息编号>',
    'downloads.location': '校验并查询附件的实际本地文件：<会话编号> <消息编号>',
    'downloads.start': '指定路径保存消息附件，返回异步任务：<会话编号> <消息编号> <新文件绝对路径>',
    'downloads.cancel': '取消指定附件下载：<会话编号> <消息编号>',
    'downloads.delete': '将已下载文件移入回收站，返回异步任务：<会话编号> <消息编号>',
    'simulation.download': '构造本地文件下载：<路径> <loading|done>，不支持音视频',
    'simulation.download-index': '在独立模拟配置验证下载索引：<save|reset|lookup> <文件绝对路径>；reset 清空模拟账号本地记录，lookup 可在重启后查询',
    'simulation.download-progress': '推进模拟下载进度或完成：<会话编号> <消息编号> <字节数|done>',
    'simulation.media-upload': '在独立模拟配置定格媒体上传进度：<会话编号> <消息编号> <0..100|done>，不上传',
    'peer.info': '查询已知会话或用户资料，不返回访问密钥：<会话编号>',
    'chat.members': '列出已缓存的群成员：<会话编号> [no-username]',
    'chat.draft': '查询草稿、回复、转发和暂存状态，不切换聊天：<会话编号> [话题根消息编号]',
    'message.list': '查询已缓存的消息及附件、实体：<会话编号> [条数]',
    'message.edit': '在已授权测试对话沿正式路径编辑纯文本，不修改草稿：<会话编号> <消息编号> <文字> [--account 账号下标]；异步结果用 job.status 核对',
    'message.fetch': '异步获取聊天消息，不切换界面或发送已读：<会话编号> [条数]',
    'message.media': '读取服务器返回的文件附件原始结构，含各档清晰度：<会话编号> [条数] [起始消息编号]',
    'message.media-file': '按类型保存消息附带的小文件（不超过 1 MB）：<会话编号> <消息编号> <类型> <新文件绝对路径>',
    'peer.resolve': '按用户名解析公开频道或用户，不加入或关注：<用户名>',
    'video.cover': '在媒体查看器中查看视频封面，与右键菜单一致：<会话编号> <消息编号>',
    'media.open': '在媒体查看器中打开消息里的照片或视频，与点击消息一致：<会话编号> <消息编号>',
    'media.state': '查询媒体查看器当前图片、封面来源、播放、尺寸、缩放、旋转及翻页状态',
    'media.save-image': '沿图片查看器保存链路保存当前图片或视频封面：<新的绝对路径>',
    'media.copy-check': '执行图片查看器原生复制并恢复原剪贴板，只返回复制图片的尺寸',
    'message.send-file': '直接发送指定附件，不打开文件窗口或修改草稿：<会话编号> <绝对路径> [说明] [--media] [--cover 图片路径]',
    'message.send-album': '把 2 至 10 个图片或视频作为相册发送到指定会话：<会话编号> <绝对路径> <绝对路径> [路径...]',
    'mention.resolve': '按正式编号提及逻辑解析用户：<用户编号>',
    'mention.send': '直接发送编号提及并保留草稿：<会话编号> <用户编号> <显示文字> <后续文字>',
    'settings.export': '导出指定范围的设置：<新文件绝对路径> <all|official|custom|account>',
    'settings.inspect-import': '检查设置导入结果，不修改设置：<路径> <all|official|custom|account>',
    'settings.import': '应用设置文件并报告保存结果：<路径> <all|official|custom|account>',
    'settings.verify-serialization': '在独立模拟配置中验证二进制设置迁移，不修改当前设置',

    "session.thread-settings": "查询或修改话题与子会话配置：<会话编号> <话题编号> <子会话编号> [键 值]",
    "control.mouse": "在应用控件内部点击、打开菜单或分开按下松开：<目标> <横坐标> <纵坐标> [left|right|double|press|move|release]",
    "language.get": "查询当前语言包的文案与原文：<翻译键>",
    "crash.log": "读取当前调试配置的崩溃日志",
    "iv.open-file": "打开本地文章预览：<文件路径>",
    "iv.open-media-sample": "在独立模拟模式打开本地媒体文章：<图片一> <图片二> <视频>",
    "iv.open-editor": "在独立模拟模式打开空白文章编辑窗口，不发送消息",
    "iv.toggle-search": "切换当前活动文章预览或编辑器窗口的搜索栏",
    "iv.open-site": "打开内置网页浏览窗口：<TON 站点网址>",
    "window.close": "请求关闭当前选定窗口，保留正常关闭确认流程",
    "session.list": "列出本地账号与当前激活账号",
    "session.activate": "切换本地账号：<索引>",
    "session.peer-settings": "查询或修改会话级设置：<会话编号> [键 值]",
    "privacy.get": "查询已加载的服务端隐私配置",
    "privacy.set": "提交服务端隐私配置：<键> <值>，需要真实登录",
    "privacy.reload": "重新请求服务端隐私配置，需要真实登录",
    "settings.schema": "列出设置值、类型与完整键名：[前缀]",
    "page.list": "查询全部官方与定制设置入口：[关键词]",
    "page.sections": "列出可直接打开的设置页与子页键名",
    "page.current": "查询当前页面、设置区宽窄布局与窗口布局",
    "chat.folder": "列出或切换聊天文件夹：[编号|all]",
    "chat-filter.list": "查询聊天分组的服务器条件、本地规则和实际行数",
    "chat-filter.rules": "查询或修改已保存分组的本地规则：<编号> [<包含规则> <排除规则>]",
    "chat-filter.check": "查询某聊天的本地命中、最终包含与实际成员状态：<分组编号> <会话编号>",
    "chat-filter.save": "在已授权测试账号创建或更新分组：<JSON>，支持 id、title、flags、always、never、include、exclude；异步结果用 job.status 核对",
    "chat-filter.remove": "在已授权测试账号删除分组：<编号>；异步结果用 job.status 核对",
    "chat-filter.edit": "打开原生聊天分组编辑弹窗：<编号>",
    "chat-filter.reload": "通过官方接口重新加载聊天分组，随后核对本地规则是否保留",
    "chat.profile": "打开对话资料页：<peerId> [--side]",
    "chat.search-state": "查询当前聊天搜索条件、选中结果、分页和列表位置",
    "chat.pinned": "打开对话的置顶消息页：<peerId>",
    "chat.admin-log": "打开频道或超级群组的管理日志：<peerId>",
    "action.list": "列出官方快捷动作",
    "action.run": "按绑定按键触发官方快捷动作，应用窗口须在前台：<名称>",
    "control.get": "查询控件当前值、状态与动作：<目标>",
    "control.set": "修改控件值并触发业务回调：<目标> <值>",
    "control.action": "执行控件公开的动作：<目标> <动作>",
    "filter.list": "列出全部过滤规则",
    "filter.put": "添加或更新过滤规则：<规则 JSON>",
    "filter.remove": "移除指定过滤规则：<编号>",
    "filter.exclusions": "列出全局规则的会话排除项",
    "filter.exclude": "修改全局规则排除项：<规则编号> <会话编号> <true|false>",
    "filter.check": "检查消息实际过滤结果：<会话编号> <消息编号>",
    "filter.visible": "查询或修改过滤消息显示状态：<会话编号> [true|false]",
    "storage.deleted": "查询本地已删除消息：<会话编号> [条数] [关键词]",
    "storage.edits": "查询本地编辑历史：<会话编号> <消息编号> [条数]",
    "storage.verify-archive": "在临时数据库验证留档加密、篡改拒绝和旧库迁移，仅限独立模拟模式",
    "storage.seed-archive": "在独立模拟配置保存并核对固定留档样本，供口令修改与重启验证",
    "message.inspect": "查询消息正文与删除、过滤、视图状态：<会话编号> <消息编号>",
    "message.shot": "打开消息截图预览：<会话编号> <消息编号>...",
    "simulation.remove-message": "销毁本地模拟消息，验证消息消失后的界面：<会话编号> <消息编号>",
    "simulation.remove-topic": "删除独立模拟配置中的话题，返回删除前后状态：<会话编号> <话题根消息编号>",
    "simulation.archive": "在模拟模式本地移入或移出归档，验证列表增删：<会话编号> <on|off>",
    "message.translate": "调用消息业务逻辑在原气泡翻译：<会话编号> <消息编号>",
    "message.show-original": "恢复消息原文并取消待处理翻译：<会话编号> <消息编号>",
    "message.edit-local": "在模拟模式触发原生编辑流程：<会话编号> <消息编号> <文字>",
    "message.delete-local": "在模拟模式触发原生删除流程：<会话编号> <消息编号>",
    "text.process": "验证文本处理与实体偏移：<send|edit|receive|auto-space|zalgo> <文字> [实体 JSON]",
    "text.glyphs": "逐个码点用界面字体排版，返回各字体负责的区间与缺字区间：<UTF-8 文件> [附加回退字体...]",
    "translate.start": "按当前翻译服务发起请求：<语言> <文字>",
    "translate.clear-cache": "清空应用翻译缓存",
    "emoji.list": "查询当前表情包、已安装包与预设",
    "emoji.import": "导入字体表情包：<字体路径>",
    "emoji.install": "下载并安装预设表情包：<预设编号>",
    "emoji.select": "切换已安装表情包：<编号>",
    "emoji.cancel": "取消预设表情包下载：<预设编号>",
    "logo.import": "导入左上角图标，与设置页一致：<图片路径>",
    "logo.reset": "恢复默认左上角图标",
    "feature.status": "查询窗口材质、隐私遮挡、翻译与表情包状态",
    "forward.status": "查询转发任务进度：<会话编号>",
    "forward.cancel": "取消正在运行的转发任务：<会话编号>",
    "job.status": "查询异步任务结果：<任务编号>",
    "job.forget": "移除已结束任务的查询记录：<任务编号>",
    "app.quit": "正常退出调试应用",
}


COMMAND_CATEGORY_LABELS = {
    "downloads": "下载业务与分类",
    "mention": "编号提及",
    "peer": "用户与会话资料",
    "action": "官方快捷动作",
    "crash": "崩溃信息",
    "emoji": "字体表情包",
    "feature": "定制功能状态",
    "filter": "消息过滤规则",
    "forward": "转发任务",
    "job": "异步任务",
    "privacy": "服务端隐私设置",
    "text": "文本处理",
    "translate": "文本翻译",
    "app": "应用生命周期",
    "session": "会话与消息",
    "chat": "会话导航与消息统计",
    "message": "消息样本与发送",
    "notification": "通知触发",
    "window": "窗口尺寸与状态",
    "anim": "动画调试",
    "theme": "主题与聊天背景",
    "page": "页面导航",
    "settings": "设置读写",
    "ghost": "隐身模式",
    "cache": "会话与媒体缓存",
    "storage": "已删除消息与编辑历史",
    "screenshot": "截图",
    "control": "控件树与合成交互",
    "simulation": "模拟模式：固定场景与临时触发",
}


def print_command_help(subparsers) -> None:
    # argparse 只在子命令 action 上保留注册时的帮助文本。
    categories = {}
    for action in subparsers._choices_actions:
        category = action.dest.partition(".")[0]
        categories.setdefault(category, []).append((action.dest, action.help))

    print("用法：app-debug <命令> [参数]")
    print("查看某个命令的参数：app-debug <命令> --help")
    print("多条指令用裸 + 分隔，按顺序执行，任一条失败即中止。")
    print("\n可用命令（按功能分组）：")
    for category in sorted(categories):
        label = COMMAND_CATEGORY_LABELS.get(category, category)
        print(f"\n{label}（{category}）")
        for command, description in sorted(categories[category]):
            print(f"  {command:<44} {description}")


def key_name(value: str) -> str:
    names = ("escape", "backspace", "up", "down", "left", "right", "enter", "tab", "space")
    if value in names or (value.isascii() and value.isdigit() and len(value) <= 16):
        return value
    if value.strip():
        return value
    raise argparse.ArgumentTypeError("Provide one key combination, such as Ctrl+O")


def register_commands(sub) -> None:
    for name, description in GENERIC_COMMANDS.items():
        command = sub.add_parser(name, help=description, description=description)
        command.add_argument("params", nargs=argparse.REMAINDER)
    command = sub.add_parser("app.start", help="启动 Debug 应用：未运行时启动并核对本机 IPC，已在运行时连接同一实例")
    command.add_argument("--profile", help="选择并记住独立调试配置，default 使用原默认目录")
    command.add_argument("--background", action="store_true", help="启动时进入托盘，不主动显示窗口")
    command.add_argument("--offline", action="store_true", default=None, help="从启动起禁止连接 Telegram，重启恢复联网")
    focus = command.add_mutually_exclusive_group()
    focus.add_argument("--no-focus", action="store_true", help="新启动时显示窗口但不取得系统焦点")
    focus.add_argument("--focus-mode", choices=("focus", "no-focus"), help="只切换已运行实例的调试焦点策略，不启动新进程")
    command = sub.add_parser("app.ensure", help="app.start 的等价写法")
    command.add_argument("--profile", help="选择并记住独立调试配置，default 使用原默认目录")
    command.add_argument("--background", action="store_true", help="启动时进入托盘，不主动显示窗口")
    command.add_argument("--offline", action="store_true", default=None, help="从启动起禁止连接 Telegram，重启恢复联网")
    focus = command.add_mutually_exclusive_group()
    focus.add_argument("--no-focus", action="store_true", help="新启动时显示窗口但不取得系统焦点")
    focus.add_argument("--focus-mode", choices=("focus", "no-focus"), help="只切换已运行实例的焦点策略")
    command = sub.add_parser("app.restart", help="先停止再启动 Debug 应用，重新编译后用它启动新产物")
    command.add_argument("--profile", help="选择并记住独立调试配置，default 使用原默认目录")
    command.add_argument("--background", action="store_true", help="启动时进入托盘，不主动显示窗口")
    command.add_argument("--offline", action="store_true", default=None, help="从启动起禁止连接 Telegram，重启恢复联网")
    command.add_argument("--no-focus", action="store_true", help="重新启动后显示窗口但不取得系统焦点")
    command = sub.add_parser("app.stop", help="停止已核对的 Debug 实例并确认进程和端点退出")
    command.add_argument("--profile", help="选择要停止的调试配置")
    command.add_argument("--force", action="store_true", help="模拟结束任务，跳过正常退出；仍核对进程路径")
    sub.add_parser("app.ping", help="探活，返回 pong")
    sub.add_parser("app.status", help="查询 Debug 进程、实例标识、配置和应用状态")
    sub.add_parser("app.info", help="app.status 的兼容写法")
    command = sub.add_parser("app.check-update", help="触发更新检查；独立离线配置可指定回环 HTTP 更新源")
    command.add_argument("prefix", nargs="?", help="本地 HTTP 前缀，例如 http://127.0.0.1:20101")
    sub.add_parser("app.update-info", help="查询更新源、下载状态、字节数和已验签版本")
    sub.add_parser("app.install-update", help="在独立离线配置中沿正式重启路径安装已验签更新")
    sub.add_parser("app.help", help="列出服务端已注册的全部指令名")
    command = sub.add_parser("player.state", help="查询当前媒体的播放状态")
    command.add_argument("kind", nargs="?", choices=("song", "voice"))

    command = sub.add_parser("settings.keys", help="列出全部设置键名")
    command.add_argument("prefix", nargs="?")
    command = sub.add_parser("settings.dump", help="导出全部设置为 JSON")
    command.add_argument("prefix", nargs="?")
    command = sub.add_parser("settings.get", help="查询单个设置值")
    command.add_argument("key")
    command = sub.add_parser("settings.set", help="修改设置，按当前类型解析取值")
    command.add_argument("key")
    command.add_argument("value")
    command = sub.add_parser("page.open", help="打开设置页：page.sections 中的键名或 page.list 中的编号")
    command.add_argument("section")
    sub.add_parser("theme.reset-background", help="重置聊天背景到默认壁纸")
    command = sub.add_parser("theme.set", help="切换浅色或暗色主题")
    command.add_argument("state", choices=["dark", "light"])

    command = sub.add_parser("simulation.enter", help="进入模拟模式，自动构造分类会话和消息状态")
    command.add_argument("userId", nargs="?")

    sub.add_parser("simulation.list", help="列出固定场景的名称、键名与会话编号")
    sub.add_parser("simulation.clear", help="清除临时提示并恢复普通列表")
    command = sub.add_parser("simulation.trigger", help="列出或触发临时提示，none 恢复普通列表")
    command.add_argument("key", nargs="?", default="list")
    command = sub.add_parser("simulation.open", help="打开模拟模式自动生成的固定场景")
    command.add_argument("key")
    command.add_argument("--view", choices=("main", "alternate", "scheduled", "shortcuts", "pinned", "actions", "report", "join-replies", "topic-unread", "topic-closed", "topic-general", "topic-pinned", "topic-long", "topic-french", "source-self", "source-private", "source-channel", "source-hidden"), default="main", help="主聊天、计划消息、置顶、管理、话题或收藏来源")

    command.add_argument("--input", choices=("keep", "empty", "reply", "edit", "forward"), default="keep", help="保留、清空、回复、编辑或转发输入状态，仅用于普通私聊和话题")

    command = sub.add_parser("simulation.message", help="往模拟模式插入本地文本消息，默认收藏夹，验证渲染与隐藏逻辑")
    command.add_argument("text", help="消息文本")
    command.add_argument("--from", dest="from_user", metavar="USER_ID", help="指定另一个模拟用户作为发送者")
    command.add_argument("--blocked", action="store_true", help="把发送者标记为已拉黑（真拉黑）")
    command.add_argument("--shadow-ban", action="store_true", help="把发送者加入 AstraGram 影子拉黑名单")
    command.add_argument("--peer", help="插入到指定模拟对话，默认收藏夹")
    command.add_argument("--sticker", metavar="IMAGE_PATH", help="用本地图片生成静态贴纸，各边不超过 512 像素")
    command.add_argument("--photo", metavar="IMAGE_PATH", help="用本地图片生成照片，各边不超过 2048 像素")
    command.add_argument("--video", metavar="VIDEO_PATH", help="用本地视频生成视频消息，播放直接读取该文件")
    command.add_argument("--group", metavar="GROUP_ID", help="相册的正整数编号，配合 --photo 或 --video 使用")
    command.add_argument("--rich-table", action="store_true", help="生成富消息：正文段落加一张两列表格")
    command = sub.add_parser("notification.test", help="让模拟用户发一条消息，触发系统或应用自带通知；原生通知需默认配置")
    command.add_argument("text", nargs="?", help="消息文本，默认 Debug 通知测试")
    command.add_argument("--peer", metavar="USER_ID", help="发送通知的模拟用户编号，默认 830000001")
    command = sub.add_parser("notification.hover", help="给自绘通知窗口发合成的进入／离开事件，模拟鼠标悬停")
    command.add_argument("state", choices=["on", "off"], help="on 进入，off 离开")
    command = sub.add_parser("notification.click", help="点击自绘通知：open 打开对话，reply 展开回复输入框，close 关闭")
    command.add_argument("button", choices=["open", "reply", "close"], help="要点击的通知动作")
    command = sub.add_parser("chat.open", help="打开指定对话并清空导航栈；参数取 chat.list 的 peerId，缺省 Saved Messages")
    command.add_argument("peerId", nargs="?")
    command.add_argument("msgId", nargs="?", help="定位到的消息编号，缺省为对话末尾")
    command.add_argument("--new-window", action="store_true", help="通过正式入口在独立窗口打开对话")
    command = sub.add_parser("chat.preview", help="打开对话预览并返回是否允许显示")
    command.add_argument("peerId")
    command = sub.add_parser("chat.calendar", help="按消息日期浮标的入口打开日历")
    command.add_argument("peerId")
    command = sub.add_parser("chat.open-archive", help="打开归档文件夹")
    command = sub.add_parser("chat.media", help="打开对话的共享媒体分类，默认弹层；--side 在窗口够宽时放进侧栏")
    command.add_argument("peerId")
    command.add_argument("type", choices=["photo", "video", "file", "music", "link", "gif", "voice"])
    command.add_argument("--side", action="store_true", help="放进第三栏侧栏")
    command = sub.add_parser("chat.list", help="列出已加载对话的 peerId 与名称，filter 为名称子串")
    command.add_argument("filter", nargs="?")
    command = sub.add_parser("message.send", help="真实发送文本消息到指定对话，需已登录，仅限本人测试群")
    command.add_argument("peerId")
    command.add_argument("text", nargs="?", help="消息文本，多个参数以空格拼接")
    command.add_argument("extraText", nargs="*", help=argparse.SUPPRESS)
    command.add_argument("--file", dest="text_file", help="发送 UTF-8 文件内容，保留换行与引号")
    command.add_argument("--account", type=int, help="使用 session.list 中的账号下标，不切换当前界面")
    command = sub.add_parser("message.forward-reply", help="向已授权测试对话转发单条消息并回复文字，保留草稿，拒绝付费目的地")
    command.add_argument("source_peer")
    command.add_argument("message_id")
    command.add_argument("destination_peer")
    command.add_argument("text", nargs="?", help="回复文字")
    command.add_argument("--file", dest="text_file", help="UTF-8 回复文本文件")
    command = sub.add_parser("chat.history-stats", help="查询指定消息的存在、隐藏与视图状态，默认收藏夹")
    command.add_argument("msgIds", nargs="+", metavar="MSG_ID")
    command.add_argument("--peer", help="查询指定对话，默认收藏夹")
    command = sub.add_parser("window.resize", help="读或设窗口尺寸（Qt 逻辑像素）；最大化的窗口先还原再设尺寸")
    command.add_argument("size", nargs="*", type=int, metavar="WIDTH HEIGHT", help="省略则只报告当前尺寸，给出时须成对")
    command.add_argument("--focus-mode", choices=("focus", "no-focus"), help="本次动作前切换已运行实例的调试焦点策略")
    command = sub.add_parser("window.material", help="查询材质状态与绘制缓冲像素，不触发截图或重绘")
    command.add_argument("point", nargs="*", type=int, metavar="X Y")
    command = sub.add_parser("window.maximize", help="最大化或还原窗口")
    command.add_argument("maximized", choices=["true", "false"], help="true 最大化，false 还原")
    command.add_argument("--focus-mode", choices=("focus", "no-focus"), help="本次动作前切换已运行实例的调试焦点策略")
    command = sub.add_parser("window.activation", help="只切换 Qt 内部的焦点窗口与应用激活状态，不抢系统前台")
    command.add_argument("state", choices=["active", "inactive"])
    command = sub.add_parser("window.tray", help="通过真实托盘流程隐藏或恢复最近活动的主窗口")
    command.add_argument("action", choices=["hide", "show"])
    command.add_argument("--focus-mode", choices=("focus", "no-focus"), help="本次动作前切换已运行实例的调试焦点策略")
    command = sub.add_parser("window.focus-mode", help="查询或切换运行中实例的焦点策略，不启动新进程")
    command.add_argument("mode", nargs="?", choices=("focus", "no-focus"), help="省略时只报告当前模式")
    command = sub.add_parser("anim.speed", help="查询或临时调整过渡动画速度：0.1 放慢十倍，2 加快一倍，1 恢复；不保存")
    command.add_argument("speed", nargs="?", type=float, help="0.01 至 10，省略则只报告当前速度")

    sub.add_parser("cache.badges", help="查询徽标名单的本地恢复状态和后台刷新状态")
    command = sub.add_parser("cache.trace-history", help="只跟踪当前账号指定会话的缓存诊断，重启后恢复关闭")
    command.add_argument("params", nargs=argparse.REMAINDER, help="会话编号或 off；切换目标会清空旧诊断")
    command = sub.add_parser("cache.history-info", help="查询历史缓存实际连续区间、消息数量和最近诊断事件")
    command.add_argument("params", nargs=argparse.REMAINDER, help="会话编号，可附话题编号和收藏来源编号")
    command = sub.add_parser("cache.media-info", help="只查询消息媒体内存状态、磁盘缓存字节与动画表情名单")
    command.add_argument("params", nargs=argparse.REMAINDER, help="会话编号和消息编号，可附 reply、attached、solution 或 answer:N")
    sub.add_parser("cache.media-stats", help="查询媒体和消息分类、聊天归属及缓存大小")
    command = sub.add_parser("cache.media-clear", help="清理选定本机缓存；all 只包含媒体，消息需显式选 messages")
    command.add_argument("categories", help="all 或 images,stickers,documents,avatars,other,messages")
    command.add_argument("peer", nargs="?", help="指定聊天编号，否则作用于当前账号全部缓存")
    command = sub.add_parser("cache.media-retention", help="查询或保存某类聊天媒体的保留天数；0 表示永久")
    command.add_argument("type", choices=["private", "groups", "channels", "stories"])
    command.add_argument("days", nargs="?", type=int, choices=[0, 1, 2, 7, 30])

    command = sub.add_parser("settings.account", help="按账号编号查询或保存隐身、主播模式设置")
    command.add_argument("user", type=int, help="稳定账号编号")
    command.add_argument("key", nargs="?", choices=["ghost.enabled", "streamer.enabled"])
    command.add_argument("value", nargs="?", choices=["true", "false"])

    sub.add_parser("ghost.status", help="查询当前账号独立保存的隐身模式状态")

    sub.add_parser("storage.stats", help="读保存开关与数据库文件大小")

    command = sub.add_parser("screenshot.take", help="截图到 build/screenshots/，默认 WebP 质量 40")
    mode = command.add_mutually_exclusive_group()
    mode.add_argument("--popup", action="store_true", help="改为截取活动浮动菜单")
    mode.add_argument("--animation", action="store_true", help="通过切页动画的保护接口截图")
    mode.add_argument("--buffer", action="store_true", help="保存已绘制的窗口缓冲，不主动重绘，便于检查动画残影")
    mode.add_argument("--notification", action="store_true", help="改为截取应用自绘通知，合成到底色上")
    mode.add_argument("--screen", action="store_true", help="改为从屏幕拷贝窗口区域，包含系统材质；窗口须可见且未被遮挡")
    command.add_argument("--bg", default="#5b6b7f", help="--notification 的底色，格式 #RRGGBB")
    command.add_argument("--high-quality", action="store_true", help="保存原尺寸无损 PNG，仅供用户查看，助手默认不查看")

    command = sub.add_parser("control.list", help="列出活动窗口的控件树：标识、类名、几何、可见性")
    command.add_argument("filter", nargs="?", help="子串过滤，匹配 objectName/类名/accessibleName/文本")
    command.add_argument("--all", action="store_true", help="扫全部顶层窗口（含菜单、弹层）")
    command = sub.add_parser("control.fonts", help="列出设置卡片页内文字控件的字号、粗细与左缩进（样式像素）")
    command.add_argument("filter", nargs="?", help="按文字子串过滤")
    command = sub.add_parser("control.click", help="点击控件：按钮直接执行控件动作，其余控件投递鼠标事件；按 objectName/accessibleName 或 #序号 寻址")
    command.add_argument("target", help="objectName（如 mainMenuButton）、accessibleName 或 #序号")
    command.add_argument("--all", action="store_true", help="#序号 按 control.list --all 的全顶层序号寻址")
    command.add_argument("--mouse", action="store_true", help="从窗口命中测试后投递鼠标事件，检查按钮是否被遮挡")
    command = sub.add_parser("control.scroll", help="读取或设置可见滚动区的位置")
    command.add_argument("target", help="滚动区名称或 control.list 默认模式的 #序号")
    command.add_argument("top", nargs="?", type=int, help="滚动位置，不传时只读取")
    command = sub.add_parser("control.hover", help="设置按钮悬停绘制状态，不触发点击")
    command.add_argument("target", help="按钮名称或 control.list 默认模式的 #序号")
    command.add_argument("state", choices=("on", "off"), help="开启或关闭悬停状态")
    command = sub.add_parser("control.ripple", help="临时显示按钮完整点击圆，不点击或移动系统鼠标")
    command.add_argument("target", help="按钮名称或 control.list 默认模式的 #序号")
    command.add_argument("state", choices=("on", "off"), help="开启或关闭完整点击圆")
    command = sub.add_parser("control.key", help="向控件合成按键，用于菜单导航、关闭和验证码输入")
    command.add_argument("target", help="控件名称、#序号或 @menu")
    command.add_argument("key", type=key_name, help="原有导航键、最多 16 位数字，或单个组合，如 Ctrl+O；不接受多步快捷键")
    command = sub.add_parser("control.shortcut", help="向指定控件内已注册的快捷键投递事件，不操作系统键盘")
    command.add_argument("target", help="控件名称或 #序号")
    command.add_argument("sequence", help="快捷键组合，如 Ctrl+K")
    command = sub.add_parser("control.pointer", help="向控件内部位置合成移动事件，不移动系统鼠标；省略坐标时离开")
    command.add_argument("target", help="控件名称或 control.list 默认模式的 #序号")
    command.add_argument("point", nargs="*", type=int, metavar="X Y", help="控件内的坐标，必须成对；省略则清除上一次合成悬停")
    command = sub.add_parser("control.input", help="修改可见输入框的文字，验证输入布局，不触发发送")
    command.add_argument("target", help="输入框的 objectName，如 messageInput")
    command.add_argument("text", nargs="?", help="待输入文字，空字符串用于清空")
    command.add_argument("--file", dest="text_file", help="按 UTF-8 读取文字，保留换行和引号")
    command = sub.add_parser("control.drop-files", help="仅在模拟模式向控件拖入本地文件，不点击发送")
    command.add_argument("target", help="目标控件名称，如 messageInput")
    command.add_argument("paths", nargs="+", help="本地文件路径")


def _optional(value: str | None) -> list[str]:
    return [] if value is None else [value]


def _option(name: str, value: str | int | None) -> list[str]:
    return [] if value is None else [name, str(value)]


def _point(values: list[int], command: str) -> list[str]:
    if len(values) not in (0, 2):
        raise ValueError(f"{command} requires both coordinates.")
    return list(map(str, values))


def server_args(args: argparse.Namespace) -> list[str]:
    command = args.command
    if command in GENERIC_COMMANDS:
        return args.params
    if command in ("settings.keys", "settings.dump", "app.check-update"):
        return _optional(args.prefix)
    if command == "player.state":
        return _optional(args.kind)
    if command == "simulation.open":
        return [args.key, "--view", args.view, "--input", args.input]
    if command == "simulation.trigger":
        return [args.key]
    if command in ("control.hover", "control.ripple"):
        return [args.target, args.state]
    if command == "control.key":
        return [args.target, args.key]
    if command == "control.shortcut":
        return [args.target, args.sequence]
    if command == "control.pointer":
        return [args.target, *_point(args.point, command)]
    if command == "control.scroll":
        return [args.target, *([] if args.top is None else [str(args.top)])]
    if command == "control.input":
        if (args.text is None) == (args.text_file is None):
            raise ValueError("Provide exactly one of text or --file.")
        value = args.text if args.text_file is None else Path(args.text_file).read_text(encoding="utf-8")
        return [args.target, "b64:" + base64.b64encode(value.encode("utf-8")).decode("ascii")]
    if command == "control.drop-files":
        return [args.target, *(str(Path(path).resolve()) for path in args.paths)]
    if command == "settings.get":
        return [args.key]
    if command == "settings.set":
        return [args.key, args.value]
    if command == "page.open":
        return [args.section]
    if command == "theme.set":
        return [args.state]
    if command == "control.list":
        return [*_optional(args.filter), *(["--all"] if args.all else [])]
    if command == "control.fonts":
        return _optional(args.filter)
    if command == "control.click":
        return [args.target, *(["--all"] if args.all else []), *(["--mouse"] if args.mouse else [])]
    if command == "simulation.enter":
        return _optional(args.userId)
    if command == "simulation.message":
        parts = [args.text, *_option("--from", args.from_user), *_option("--peer", args.peer)]
        for flag in ("blocked", "shadow_ban", "rich_table"):
            if getattr(args, flag):
                parts.append("--" + flag.replace("_", "-"))
        for option in ("sticker", "photo", "video"):
            if path := getattr(args, option):
                parts.extend(["--" + option, str(Path(path).resolve())])
        return parts + _option("--group", args.group)
    if command == "notification.test":
        return [*_optional(args.text), *_option("--peer", args.peer)]
    if command in ("notification.hover", "window.activation"):
        return [args.state]
    if command == "notification.click":
        return [args.button]
    if command == "chat.open":
        return [*_optional(args.peerId), *_optional(args.msgId), *(["--new-window"] if args.new_window else [])]
    if command in ("chat.preview", "chat.calendar"):
        return [args.peerId]
    if command == "chat.media":
        return [args.peerId, args.type, *(["--side"] if args.side else [])]
    if command == "chat.list":
        return _optional(args.filter)
    if command == "message.send":
        if args.text_file is not None:
            if args.text is not None or args.extraText:
                raise ValueError("Text and --file are mutually exclusive.")
            text = ["--file", str(Path(args.text_file).resolve())]
        elif args.text is not None:
            text = [" ".join([args.text, *args.extraText])]
        else:
            raise ValueError("Provide message text or --file.")
        return [args.peerId, *text, *_option("--account", args.account)]
    if command == "message.forward-reply":
        parts = [args.source_peer, args.message_id, args.destination_peer]
        if args.text_file is not None:
            if args.text is not None:
                raise ValueError("Text and --file are mutually exclusive.")
            return [*parts, "--file", str(Path(args.text_file).resolve())]
        return parts + _optional(args.text)
    if command == "chat.history-stats":
        return args.msgIds + _option("--peer", args.peer)
    if command == "window.resize":
        return _point(args.size, command) + _option("--focus-mode", args.focus_mode)
    if command == "window.material":
        return _point(args.point, command)
    if command == "window.maximize":
        return [args.maximized, *_option("--focus-mode", args.focus_mode)]
    if command == "window.tray":
        return [args.action, *_option("--focus-mode", args.focus_mode)]
    if command == "window.focus-mode":
        return _optional(args.mode)
    if command == "anim.speed":
        return [] if args.speed is None else [str(args.speed)]
    if command == "settings.account":
        if (args.key is None) != (args.value is None):
            raise ValueError("Provide both the setting key and value.")
        return [str(args.user), *_optional(args.key), *_optional(args.value)]
    if command == "cache.media-clear":
        return [args.categories, *_optional(args.peer)]
    if command in ("cache.trace-history", "cache.history-info", "cache.media-info"):
        return args.params
    if command == "cache.media-retention":
        return [args.type] if args.days is None else [args.type, str(args.days)]
    return []
