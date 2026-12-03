#ifdef _DEBUG
#include "extras/debug/commands/commands_internal.h"

#include "extras/debug/debug_login.h"
#include "extras/data/conversation_cache.h"
#include "extras/data/conversation_cache_serialization.h"

#include "main/main_session.h"
#include "mainwidget.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_session.h"
#include "data/data_history_messages.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_inner_widget.h"
#include "history/view/media/history_view_media.h"
#include "history/view/media/history_view_media_unwrapped.h"
#include "history/view/media/history_view_sticker.h"
#include "history/view/history_view_chat_section.h"
#include "history/view/history_view_list_widget.h"
#include "history/view/history_view_message.h"
#include "history/view/history_view_item_animation.h"
#include "ui/widgets/elastic_scroll.h"
#include "mtproto/mtp_instance.h"
#include "window/window_session_controller.h"
#include "apiwrap.h"

#include <QtCore/QCryptographicHash>

namespace ExtrasDebug::Commands {
namespace {

using json = nlohmann::json;

// 与登录页共用初始化入口，场景数据随会话创建，不依赖客户端环境变量。
[[nodiscard]] Result enterSimulationMode(const QStringList &args) {
	if (args.size() > 1) {
		return Result::Err(u"usage: simulation.enter [userId]"_q);
	}
	auto userId = int64(999999999);
	if (args.size() == 1) {
		auto ok = false;
		userId = args.front().toLongLong(&ok);
		if (!ok || userId <= 0) {
			return Result::Err(u"expected a positive integer userId"_q);
		}
	}
	if (const auto error = enterSimulation(userId); !error.isEmpty()) {
		return Result::Err(error);
	}
	return Result::Ok(Compact(json{
		{ "userId", ActiveSession()->userId().bare },
		{ "note", "local simulation mode" },
	}));
}

[[nodiscard]] Result cacheState(const QStringList &args) {
	if (args.size() > 1) {
		return Result::Err(u"usage: cache.state [peerId]"_q);
	}
	const auto session = ActiveSession();
	if (!session) {
		return Result::Err(u"no active session"_q);
	}
	const auto stats = session->conversationCache().stats();
	const auto preload = session->conversationCache().preloadStats();
	const auto controller = session->tryResolveWindow();
	const auto active = controller ? controller->activeChatsFilterCurrent() : 0;
	auto &filters = session->data().chatsFilters();
	auto result = json{
		{ "available", stats.available },
		{ "restoredDialogs", stats.restoredDialogs },
		{ "cachedHistories", stats.histories },
		{ "loadedMessages", stats.loadedMessages },
		{ "hits", stats.hits },
		{ "misses", stats.misses },
		{ "messageDataHits", stats.messageDataHits },
		{ "preloadQueued", preload.queued },
		{ "preloadCacheHits", preload.cacheHits },
		{ "preloadNetworkRequests", preload.networkRequests },
		{ "preloadCancellations", preload.cancellations },
		{ "preloadActive", preload.active.value },
		{ "filtersLoaded", filters.loaded() },
		{ "activeFilter", active },
		{ "defaultFilter", filters.defaultId() },
		{ "dialogs", session->data().chatsList()->indexed()->size() },
		{ "activeRows", active ? filters.chatsList(active)->indexed()->size()
			: session->data().chatsList()->indexed()->size() },
		{ "connectionState", session->api().instance().dcstate() },
	};
	auto preloaded = json::array();
	for (const auto peer : preload.ready) {
		preloaded.push_back(peer.value);
	}
	result["preloadedPeers"] = std::move(preloaded);
	auto tabs = json::array();
	for (const auto &filter : filters.list()) {
		const auto list = filter.id() ? filters.chatsList(filter.id())
			: session->data().chatsList();
		tabs.push_back({ { "id", filter.id() },
			{ "rows", list->indexed()->size() }, { "loaded", list->loaded() } });
	}
	result["tabs"] = std::move(tabs);
	const auto archive = session->data().folderLoaded(Data::Folder::kId);
	result["archiveRows"] = archive ? archive->chatsList()->indexed()->size() : 0;
	if (controller) {
		for (const auto widget : controller->content()->findChildren<QWidget*>()) {
			const auto chat = dynamic_cast<HistoryView::ChatWidget*>(widget);
			if (!chat || !chat->isVisible()) {
				continue;
			}
			for (const auto child : chat->findChildren<QWidget*>()) {
				const auto list = dynamic_cast<HistoryView::ListWidget*>(child);
				if (!list || !list->isVisible()) {
					continue;
				}
				const auto scroll = list->delegate()->listScrollArea();
				Expects(scroll != nullptr);
				const auto visibleTop = scroll->scrollTop();
				const auto visibleBottom = visibleTop + scroll->height();
				const auto first = list->lookupItemByY(visibleTop);
				const auto last = list->lookupItemByY(visibleBottom - 1);
				result["view"] = {
					{ "peerId", chat->peer()->id.value },
					{ "empty", list->isEmpty() },
					{ "firstId", first ? first->data()->id.bare : 0 },
					{ "lastId", last ? last->data()->id.bare : 0 },
					{ "visibleTop", visibleTop },
					{ "visibleBottom", visibleBottom },
					{ "atTopKnown", list->loadedAtTopKnown() },
					{ "atBottomKnown", list->loadedAtBottomKnown() },
					{ "atBottom", list->loadedAtBottom() },
				};
				break;
			}
			break;
		}
		if (const auto list = controller->content()->findChild<QWidget*>(u"dialogsList"_q)) {
			result["rendered"] = {
				{ "firstFilter", list->property("firstPaintFilter").toLongLong() },
				{ "firstRows", list->property("firstPaintRows").toInt() },
				{ "firstWaiting", list->property("firstPaintWaiting").toBool() },
				{ "currentFilter", list->property("paintedFilter").toLongLong() },
				{ "currentRows", list->property("paintedRows").toInt() },
				{ "hiddenAllPaints", list->property("hiddenAllPaints").toInt() },
			};
		}
	}
	if (!args.empty()) {
		const auto peer = findPeer(args.front());
		if (!peer) {
			return Result::Err(u"unknown peer"_q);
		}
		const auto history = session->data().history(peer);
		const auto latest = history->messages().snapshot({ ServerMaxMsgId - 1, 50, 0 });
		result["history"] = {
			{ "inboxReadTillKnown", history->inboxReadTillKnown() },
			{ "inboxReadTillId", history->inboxReadTillId().bare },
			{ "outboxReadTillId", history->outboxReadTillId().bare },
			{ "unreadCountKnown", history->unreadCountKnown() },
			{ "unreadCount", history->unreadCount() },
			{ "empty", history->isEmpty() },
			{ "minId", history->minMsgId().bare },
			{ "maxId", history->maxMsgId().bare },
			{ "atTop", history->loadedAtTop() },
			{ "atBottom", history->loadedAtBottom() },
			{ "archived", history->folder() != nullptr },
			{ "latestSliceMessages", latest.messageIds.size() },
			{ "latestSliceTotal", latest.count ? json(*latest.count) : json(nullptr) },
			{ "latestSliceSkippedAfter", latest.skippedAfter
				? json(*latest.skippedAfter) : json(nullptr) },
		};
	}
	return Result::Ok(Compact(result));
}

[[nodiscard]] Result cacheRead(const QStringList &args) {
	if (args.empty() || args.size() > 4) {
		return Result::Err(u"usage: cache.read <peerId> [offsetId] [addOffset] [limit]"_q);
	}
	const auto session = ActiveSession();
	const auto peer = session ? findPeer(args.front()) : nullptr;
	if (!peer) {
		return Result::Err(u"unknown peer"_q);
	}
	auto values = std::array<int, 3>{ 0, 0, 50 };
	for (auto i = 1; i < args.size(); ++i) {
		auto ok = false;
		values[i - 1] = args[i].toInt(&ok);
		if (!ok) {
			return Result::Err(u"expected integer query parameters"_q);
		}
	}
	if (values[0] < 0 || values[2] < 1 || values[2] > 1000) {
		return Result::Err(u"offsetId must be nonnegative and limit must be between 1 and 1000"_q);
	}
	const auto job = beginJob("cache-read");
	session->lifetime().add([job] { finishJob(job, false, "session closed"); });
	session->conversationCache().getHistory({
		.key = { peer->id },
		.offsetId = values[0],
		.addOffset = values[1],
		.limit = values[2],
		.allowNearest = values[0] == 0,
	}, [=](std::optional<Extras::CachedHistorySlice> slice) {
		if (!slice) {
			finishJob(job, true, json{ { "hit", false } });
			return;
		}
		auto ids = json::array();
		slice->messages.match([](const MTPDmessages_messagesNotModified &) {
		}, [&](const auto &data) {
			for (const auto &message : data.vmessages().v) {
				ids.push_back(IdFromMessage(message).bare);
			}
		});
		const auto bytes = Extras::CacheSerialization::encode(slice->messages);
		finishJob(job, true, json{
			{ "hit", true }, { "ids", ids },
			{ "atTop", slice->atTop }, { "atBottom", slice->atBottom },
			{ "digest", QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString() },
		});
	});
	return jobStarted(job);
}

// 只采集现有布局，不触发排版、重绘或网络请求。
[[nodiscard]] Result cacheLayout(const QStringList &args) {
	if (args.size() != 1) {
		return Result::Err(u"usage: cache.layout <peerId>"_q);
	}
	const auto session = ActiveSession();
	const auto peer = session ? findPeer(args.front()) : nullptr;
	const auto controller = session ? session->tryResolveWindow() : nullptr;
	if (!peer || !controller) {
		return Result::Err(u"no session window or unknown peer"_q);
	}
	const auto history = session->data().history(peer);
	auto result = json{
		{ "timeMs", crl::now() },
		{ "peerId", peer->id.value },
		{ "visible", false },
	};
	auto rows = json::array();
	auto overlays = json::array();
	const auto widgets = controller->content()->findChildren<QWidget*>();
	for (const auto widget : widgets) {
		const auto name = widget->objectName();
		if (widget->isVisible()
			&& (name == u"history-first-load-fade"_q
				|| name == u"history-cache-refresh-fade"_q)) {
			overlays.push_back({ { "x", widget->x() }, { "y", widget->y() },
				{ "width", widget->width() }, { "height", widget->height() },
				{ "name", name.toStdString() } });
		}
	}
	for (const auto widget : widgets) {
		if (!widget->isVisible()) {
			continue;
		}
		const auto legacy = dynamic_cast<HistoryInner*>(widget);
		const auto list = dynamic_cast<HistoryView::ListWidget*>(widget);
		if (!legacy && !list) {
			continue;
		}
		auto scroll = static_cast<Ui::ElasticScroll*>(nullptr);
		for (auto parent = widget->parentWidget(); parent; parent = parent->parentWidget()) {
			if ((scroll = dynamic_cast<Ui::ElasticScroll*>(parent))) {
				break;
			}
		}
		if (!scroll) {
			continue;
		}
		const auto append = [&](not_null<HistoryView::Element*> view, int top) {
			if (top < 0 || view->height() <= 0 || view->data()->history() != history) {
				return;
			}
			const auto y = top - scroll->scrollTop();
			const auto reveal = legacy
				? legacy->itemRevealState(view->data())
				: list->itemRevealState(view);
			const auto visualY = y + reveal.shift;
			if (visualY + view->height() <= 0 || visualY >= scroll->height()) {
				return;
			}
			const auto media = view->media();
			const auto unwrapped = dynamic_cast<HistoryView::UnwrappedMedia*>(media);
			const auto sticker = unwrapped
				? dynamic_cast<const HistoryView::Sticker*>(unwrapped->debugContent())
				: nullptr;
			const auto message = dynamic_cast<HistoryView::Message*>(view.get());
			const auto bubble = message ? message->debugBubbleGeometry() : QRect();
			const auto center = bubble.isEmpty()
				? QPoint(view->width() / 2, view->height() / 2)
				: bubble.center();
			const auto visualTop = top + int(std::round(reveal.shift));
			const auto hit = list
				? list->lookupItemByVisualPoint(center + QPoint(0, visualTop))
				: nullptr;
			const auto highlight = list
				? list->debugItemHighlight(view)
				: Ui::ChatPaintHighlight();
			const auto badge = view->Get<HistoryView::DateBadge>();
			rows.push_back({
				{ "id", view->data()->id.bare },
				{ "date", view->data()->date() },
				{ "viewDate", view->dateTime().toSecsSinceEpoch() },
				{ "dateBadge", badge ? badge->text.toStdString() : "" },
				{ "attachedToPrevious", view->isAttachedToPrevious() },
				{ "y", y }, { "top", top },
				{ "revealProgress", reveal.progress },
				{ "revealShift", reveal.shift },
				{ "reorderShift", list ? list->debugItemReorderShift(view) : 0. },
				{ "visualHitId", hit ? hit->data()->id.bare : 0 },
				{ "visualY", visualY },
				{ "stickerFrame", sticker ? sticker->frameIndex().value_or(-1) : -1 },
				{ "stickerFrames", sticker ? sticker->framesCount().value_or(-1) : -1 },
				{ "width", view->width() }, { "height", view->height() },
				{ "out", view->data()->out() },
				{ "outLayout", view->hasOutLayout() },
				{ "rightLayout", view->hasRightLayout() },
				{ "senderId", view->data()->from()->id.value },
				{ "highlightOpacity", highlight.opacity },
				{ "highlightRange", { highlight.range.from, highlight.range.to } },
				{ "bubble", { bubble.x(), bubble.y(), bubble.width(), bubble.height() } },
				{ "opacity", legacy
					? legacy->itemRevealOpacity(view->data())
					: list->itemRevealOpacity(view) },
				{ "mediaWidth", media ? media->width() : 0 },
				{ "mediaHeight", media ? media->height() : 0 },
			});
		};
		if (legacy) {
			for (const auto &block : history->blocks) {
				for (const auto &view : block->messages) {
					append(view.get(), legacy->itemTop(view.get()));
				}
			}
		} else {
			auto events = json::array();
			for (const auto &event : list->debugAnimationEvents()) {
				events.push_back(event.toStdString());
			}
			result["animationEvents"] = std::move(events);
			for (const auto view : list->debugItems()) {
				append(view, list->itemTop(view));
			}
		}
		const auto origin = scroll->mapTo(controller->content(), QPoint());
		result["visible"] = true;
		result["view"] = legacy ? "legacy" : "new";
		result["scrollTop"] = scroll->scrollTop();
		result["scrollMaximum"] = scroll->scrollTopMax();
		result["contentHeight"] = widget->height();
		result["viewport"] = { { "x", origin.x() }, { "y", origin.y() },
			{ "width", scroll->width() }, { "height", scroll->height() } };
		break;
	}
	result["rows"] = std::move(rows);
	result["overlays"] = std::move(overlays);
	return Result::Ok(Compact(result));
}

[[nodiscard]] Result cacheMemoryStats(const QStringList &args) {
	if (!args.empty()) {
		return Result::Err(u"usage: cache.memory-stats"_q);
	}
	const auto session = ActiveSession();
	if (!session) {
		return Result::Err(u"no active session"_q);
	}
	const auto stats = session->conversationCache().memoryStats();
	return Result::Ok(Compact(json{
		{ "histories", stats.histories },
		{ "messages", stats.messages },
		{ "messageBytes", stats.messageBytes },
		{ "evictions", stats.evictions },
		{ "diskLoads", stats.diskLoads },
		{ "maxHistories", stats.maxHistories },
		{ "maxMessages", stats.maxMessages },
		{ "maxMessageBytes", stats.maxMessageBytes },
		{ "idleTimeoutMs", stats.idleTimeout },
	}));
}

[[nodiscard]] Result cacheFlush(const QStringList &args) {
	if (!args.empty()) {
		return Result::Err(u"usage: cache.flush"_q);
	}
	const auto session = ActiveSession();
	if (!session) {
		return Result::Err(u"no active session"_q);
	}
	session->conversationCache().flush();
	return Result::Ok(u"cache writes scheduled"_q);
}

} // namespace

const HandlerMap &SessionHandlers() {
	static const auto result = HandlerMap{
		{ u"simulation.enter"_q, &enterSimulationMode },
		{ u"cache.state"_q, &cacheState },
		{ u"cache.layout"_q, &cacheLayout },
		{ u"cache.read"_q, &cacheRead },
		{ u"cache.flush"_q, &cacheFlush },
		{ u"cache.memory-stats"_q, &cacheMemoryStats },
	};
	return result;
}

} // namespace ExtrasDebug::Commands
#endif // _DEBUG
