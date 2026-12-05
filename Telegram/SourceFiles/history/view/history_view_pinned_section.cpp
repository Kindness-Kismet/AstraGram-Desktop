/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/view/history_view_pinned_section.h"
#include "window/section_background.h"
#include "window/window_animation_snapshot.h"
#include "ui/chat/floating_bar.h"

#include "extras/ui/components/chat_surface_button.h"
#include "extras/ui/components/floating_surface_host.h"
#include "history/view/history_view_list_frosted.h"

#include "api/api_messages_search.h"
#include "apiwrap.h"
#include "base/qt/qt_key_modifiers.h"
#include "base/call_delayed.h"
#include "base/event_filter.h"
#include "base/timer_rpl.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "core/shortcuts.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_participant_status.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer_values.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "data/data_shared_media.h"
#include "data/data_sparse_ids.h"
#include "data/data_user.h"
#include "history/view/controls/history_view_compose_search.h"
#include "history/view/history_view_chat_section.h"
#include "history/view/history_view_list_widget.h"
#include "history/view/history_view_top_bar_widget.h"
#include "history/view/history_view_translate_bar.h"
#include "extras/features/forward/extras_forward.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/history_view_swipe_back_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "platform/platform_specific.h"
#include "storage/storage_account.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/chat_style.h"
#include "ui/layers/generic_box.h"
#include "ui/text/format_values.h"
#include "ui/text/text_utilities.h"
#include "ui/toast/toast.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/widgets/shadow.h"
#include "ui/item_text_options.h"
#include "ui/ui_utility.h"
#include "window/window_adaptive.h"
#include "window/window_controller.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_window.h"

#include <QtCore/QMimeData>

// AyuGram includes
#include "extras/features/message_shot/message_shot.h"


namespace HistoryView {

struct PinnedThreadLifetime {
	Data::Thread *thread = nullptr;
	not_null<History*> history;
	base::weak_qptr<PinnedWidget> widget;
	base::weak_ptr<Window::Controller> rootedWindow;
	rpl::lifetime lifetime;
};

namespace {

[[nodiscard]] bool ThreadIsDying(not_null<Data::Thread*> thread) {
	if (const auto topic = thread->asTopic()) {
		const auto forum = topic->forum();
		return (forum->peer()->forum() != forum)
			|| forum->topicDeleted(topic->rootId());
	} else if (const auto sublist = thread->asSublist()) {
		const auto chat = sublist->parentChat();
		return chat && (chat->monoforum() != sublist->parent());
	}
	return false;
}

} // namespace

PinnedMemento::PinnedMemento(
	not_null<Data::Thread*> thread,
	UniversalMsgId highlightId,
	std::shared_ptr<PinnedThreadLifetime> threadLifetime)
: _thread(thread)
, _threadLifetime(std::move(threadLifetime))
, _highlightId(highlightId) {
	_list.setAroundPosition({
		.fullId = FullMsgId(_thread->peer()->id, highlightId),
		.date = TimeId(0),
	});
}

object_ptr<Window::SectionWidget> PinnedMemento::createWidget(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		Window::Column column,
		const QRect &geometry) {
	if (column == Window::Column::Third) {
		return nullptr;
	}
	const auto replacement = expired()
		? _threadLifetime->history.get()
		: ThreadIsDying(_thread)
		? _thread->owningHistory().get()
		: nullptr;
	if (replacement) {
		auto memento = ChatMemento(ChatViewId{ .history = replacement });
		return memento.createWidget(parent, controller, column, geometry);
	}
	auto result = object_ptr<PinnedWidget>(
		parent,
		controller,
		_thread,
		_threadLifetime);
	result->setInternalState(geometry, this);
	return result;
}

bool PinnedMemento::expired() const {
	return _threadLifetime && !_threadLifetime->thread;
}

not_null<Data::Thread*> PinnedMemento::getThread() const {
	if (expired()) {
		return _threadLifetime->history;
	}
	return _thread;
}

Data::ForumTopic *PinnedMemento::topicForRemoveRequests() const {
	return expired() ? nullptr : _thread->asTopic();
}

Data::SavedSublist *PinnedMemento::sublistForRemoveRequests() const {
	return expired() ? nullptr : _thread->asSublist();
}

PinnedWidget::PinnedWidget(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	not_null<Data::Thread*> thread,
	std::shared_ptr<PinnedThreadLifetime> threadLifetime)
: Window::SectionWidget(parent, controller, thread->peer())
, WindowListDelegate(controller)
, _thread(thread->migrateToOrMe())
, _history(thread->owningHistory())
, _migratedPeer(thread->asHistory()
	? thread->asHistory()->peer->migrateFrom()
	: nullptr)
, _topBar(this, controller)
, _topBarShadow(this)
, _translateBar(std::make_unique<TranslateBar>(this, controller, _history))
, _scroll(std::make_unique<Ui::ElasticScroll>(
	this,
	controller->chatStyle()->value(lifetime(), st::historyScroll)))
, _clearButton(std::make_unique<ExtrasUi::ChatSurfaceButton>(
	this,
	QString(),
	st::historyComposeButton))
, _cornerButtons(
		_scroll.get(),
		controller->chatStyle(),
		static_cast<HistoryView::CornerButtonsDelegate*>(this)) {
	controller->chatStyle()->paletteChanged(
	) | rpl::on_next([=] {
		_scroll->updateBars();
	}, _scroll->lifetime());

	Window::ChatThemeValueFromPeer(
		controller,
		thread->peer()
	) | rpl::on_next([=](std::shared_ptr<Ui::ChatTheme> &&theme) {
		_theme = std::move(theme);
		controller->setChatStyleTheme(_theme);
	}, lifetime());

	_topBar->setActiveChat(
		TopBarWidget::ActiveChat{
			.key = _thread,
			.section = Dialogs::EntryState::Section::Pinned,
		},
		nullptr);

	_topBar->move(0, 0);
	_topBar->resizeToWidth(width());
	_topBar->show();
	_topBar->setCustomTitle(tr::lng_contacts_loading(tr::now));

	_topBar->deleteSelectionRequest(
	) | rpl::on_next([=] {
		confirmDeleteSelected();
	}, _topBar->lifetime());
	_topBar->messageShotSelectionRequest(
	) | rpl::on_next([=] {
		ExtrasFeatures::MessageShot::Wrapper(_inner, [=] { clearSelected(); });
	}, _topBar->lifetime());
	_topBar->forwardSelectionRequest(
	) | rpl::on_next([=] {
		confirmForwardSelected();
	}, _topBar->lifetime());
	_topBar->noQuoteSelectionRequest(
	) | rpl::on_next([=] {
		confirmForwardNoQuoteSelected();
	}, _topBar->lifetime());
	_topBar->clearSelectionRequest(
	) | rpl::on_next([=] {
		clearSelected();
	}, _topBar->lifetime());
	_topBar->selectBetweenRequest(
	) | rpl::on_next([=] {
		_inner->selectItemsBetween();
	}, _topBar->lifetime());
	_topBar->searchRequest(
	) | rpl::on_next([=] {
		searchInPinned();
	}, _topBar->lifetime());

	_translateBar->raise();
	_topBarShadow->raise();
	controller->adaptive().value(
	) | rpl::on_next([=] {
		updateAdaptiveLayout();
	}, lifetime());

	_scroll->setHandleTouch(false);
	_scroll->setObjectName(u"pinnedScroll"_q);
	_inner = _scroll->setOwnedWidget(object_ptr<ListWidget>(
		this,
		&controller->session(),
		static_cast<ListDelegate*>(this)));
	_inner->lower();
	_scroll->move(0, _topBar->height());
	_scroll->show();
	_scroll->setOverscrollBg(QColor(0, 0, 0, 0));
	_scroll->setOverscrollEdges([=] {
		return _inner->loadedAtTopKnown() && _inner->loadedAtTop();
	}, [=] {
		return _inner->loadedAtBottomKnown() && _inner->loadedAtBottom();
	});
	_scroll->scrolls(
	) | rpl::on_next([=] {
		onScroll();
	}, lifetime());
	_scroll->lower();
	_floatingSurfaceHost = SetupListFrostedBackground({
		.root = this,
		.scroll = _scroll.get(),
		.list = _inner.data(),
		.scrolls = _scroll->scrolls(),
		.paletteChanged = controller->chatStyle()->paletteChanged(),
		.backgroundPaintRequests = paintRequest(),
		.paintBackground = SectionFrostedBackground(this, [=] {
			return _theme.get();
		}),
	});

	_inner->scrollKeyEvents(
	) | rpl::on_next([=](not_null<QKeyEvent*> e) {
		Tgw::ListScroll::Input(_inner.data());
		_scroll->keyPressEvent(e);
	}, lifetime());

	setupClearButton();
	setupTranslateBar();
	setupShortcuts();
	Window::SetupSwipeBackSection(this, _scroll.get(), _inner);

	if (threadLifetime) {
		adoptThreadLifetime(std::move(threadLifetime));
	} else if (const auto topic = _thread->asTopic()) {
		setupThreadLifetime(topic->destroyed());
	} else if (const auto sublist = _thread->asSublist()) {
		setupThreadLifetime(sublist->destroyed());
	}
}

PinnedWidget::~PinnedWidget() = default;

void PinnedWidget::setupThreadLifetime(rpl::producer<> destroyed) {
	adoptThreadLifetime(std::make_shared<PinnedThreadLifetime>(
		PinnedThreadLifetime{ .thread = _thread, .history = _history }));
	const auto raw = _threadLifetime.get();

	// 导航记录持有销毁订阅，恢复页面时沿用，避免错过正在发送的事件。
	std::move(
		destroyed
	) | rpl::on_next([=] {
		if (!base::take(raw->thread)) {
			return;
		}
		const auto widget = raw->widget.get();
		const auto window = raw->rootedWindow.get();
		if (widget) {
			widget->threadDestroyed();
		} else if (window) {
			Core::App().closeWindow(window);
		}
	}, raw->lifetime);
}

void PinnedWidget::adoptThreadLifetime(
		std::shared_ptr<PinnedThreadLifetime> threadLifetime) {
	const auto id = controller()->windowId();
	const auto rooted = (id.chat() == _thread) || (id.sublist() == _thread);
	_threadLifetime = std::move(threadLifetime);
	_threadLifetime->widget = base::make_weak(this);
	_threadLifetime->rootedWindow = rooted
		? base::make_weak(&controller()->window())
		: base::weak_ptr<Window::Controller>();
}

void PinnedWidget::threadDestroyed() {
	const auto window = &controller()->window();
	const auto id = controller()->windowId();
	if (id.chat() == _thread || id.sublist() == _thread) {
		Core::App().closeWindow(window);
		return;
	}
	showHistoryAfterThreadDestroyed(_history);
}

void PinnedWidget::setupClearButton() {
	_clearButton->setObjectName(u"chatAction.unpinAll"_q);
	Ui::ApplyChatControlSurface(
		_clearButton.get(),
		st::historyComposeCapsuleRadius);
	Data::CanPinMessagesValue(
		_history->peer
	) | rpl::on_next([=] {
		refreshClearButtonText();
	}, _clearButton->lifetime());

	_clearButton->setClickedCallback([=] {
		if (!_history->peer->canPinMessages()) {
			const auto callback = [=] {
				controller()->showBackFromStack();
			};
			Window::HidePinnedBar(
				controller(),
				_history->peer,
				_thread->topicRootId(),
				_thread->monoforumPeerId(),
				crl::guard(this, callback));
		} else {
			Window::UnpinAllMessages(controller(), _thread);
		}
	});
}

void PinnedWidget::setupTranslateBar() {
	controller()->adaptive().oneColumnValue(
	) | rpl::on_next([=, raw = _translateBar.get()](bool one) {
		raw->setShadowGeometryPostprocess([=](QRect geometry) {
			if (!one) {
				geometry.setLeft(geometry.left() + st::lineWidth);
			}
			return geometry;
		});
	}, _translateBar->lifetime());

	// 条目上下的间隙随条目一起出现，滚动补偿按整段占位计算。
	const auto reserved = [](int height) {
		auto bars = Ui::ChatBarStack();
		bars.add(height);
		return bars.height();
	};
	_translateBarHeight = 0;
	_translateBar->heightValue(
	) | rpl::on_next([=](int height) {
		const auto delta = reserved(height) - reserved(_translateBarHeight);
		_translateBarHeight = height;
		if (delta) {
			setGeometryWithTopMoved(geometry(), delta);
		}
	}, _translateBar->lifetime());

	_translateBar->finishAnimating();
}

void PinnedWidget::setupShortcuts() {
	Shortcuts::Requests(
	) | rpl::filter([=] {
		return Ui::AppInFocus()
			&& Ui::InFocusChain(this)
			&& !controller()->isLayerShown()
			&& (Core::App().activeWindow() == &controller()->window())
			&& !_history->peer->isSelf();
	}) | rpl::on_next([=](not_null<Shortcuts::Request*> request) {
		using Command = Shortcuts::Command;
		request->check(Command::Search, 1) && request->handle([=] {
			searchInPinned();
			return true;
		});
	}, lifetime());
}

std::shared_ptr<ComposeSearchState> PinnedWidget::saveSearchState() const {
	return _composeSearch ? _composeSearch->saveState() : nullptr;
}

void PinnedWidget::searchInPinned(std::shared_ptr<ComposeSearchState> state) {
	if (_history->peer->isSelf()) {
		return;
	}
	if (_composeSearch && !state) {
		_composeSearch->setInnerFocus();
		return;
	}
	_composeSearch = std::make_unique<ComposeSearch>(
		this,
		controller(),
		_history,
		nullptr,
		QString(),
		ComposeSearch::LocalSource(),
		std::move(state));
	_composeSearch->setSearchFilter(Api::SearchFilter::Pinned);
	_composeSearch->setCalendarChat(Dialogs::Key(_thread));
	_composeSearch->setCalendarJumpHandler(crl::guard(this, [=](
			FullMsgId id,
			Fn<void()> close) {
		const auto universalId = (id.peer == _history->peer->id)
			? id.msg
			: (id.msg - ServerMaxMsgId);
		SharedMediaMergedViewer(
			&_thread->session(),
			SharedMediaMergedKey(
				SparseIdsMergedSlice::Key(
					_history->peer->id,
					_thread->topicRootId(),
					_thread->monoforumPeerId(),
					_migratedPeer ? _migratedPeer->id : 0,
					universalId),
				Storage::SharedMediaType::Pinned),
			1,
			1
		) | rpl::filter([=](const SparseIdsMergedSlice &slice) {
			return (slice.size() > 0)
				|| (slice.fullCount().value_or(-1) == 0);
		}) | rpl::take(1) | rpl::on_next([=](
				const SparseIdsMergedSlice &slice) {
			if (const auto nearest = slice.nearest(universalId)) {
				showAtPosition(Data::MessagePosition{
					.fullId = *nearest,
					.date = TimeId(0),
				});
			}
			close();
		}, lifetime());
	}));
	if (const auto topic = _thread->asTopic()) {
		_composeSearch->setTopMsgId(topic->rootId());
	}

	updateSearchVisibility();
	updateControlsGeometry();
	doSetInnerFocus();

	_composeSearch->heightChanges(
	) | rpl::on_next([=] {
		updateControlsGeometry();
	}, _composeSearch->lifetime());

	_composeSearch->listShownValue(
	) | rpl::on_next([=] {
		updateSearchVisibility();
	}, _composeSearch->lifetime());

	_composeSearch->activations(
	) | rpl::on_next([=](ComposeSearch::Activation activation) {
		showAtPosition(activation.item->position());
	}, _composeSearch->lifetime());

	_composeSearch->destroyRequests(
	) | rpl::take(1) | rpl::on_next([=] {
		_composeSearch = nullptr;

		updateSearchVisibility();
		updateControlsGeometry();
		doSetInnerFocus();
	}, _composeSearch->lifetime());
}

void PinnedWidget::cornerButtonsShowAtPosition(
		Data::MessagePosition position) {
	showAtPosition(position);
}

Data::Thread *PinnedWidget::cornerButtonsThread() {
	return _thread;
}

FullMsgId PinnedWidget::cornerButtonsCurrentId() {
	return {};
}

bool PinnedWidget::cornerButtonsIgnoreVisibility() {
	return animatingShow();
}

std::optional<bool> PinnedWidget::cornerButtonsDownShown() {
	const auto top = _scroll->scrollTop() + st::historyToDownShownAfter;
	if (top < _scroll->scrollTopMax() || _cornerButtons.replyReturn()) {
		return true;
	} else if (_inner->loadedAtBottomKnown()) {
		return !_inner->loadedAtBottom();
	}
	return std::nullopt;
}

bool PinnedWidget::cornerButtonsUnreadMayBeShown() {
	return _inner->loadedAtBottomKnown();
}

bool PinnedWidget::cornerButtonsHas(CornerButtonType type) {
	return (type == CornerButtonType::Down)
		|| (type == CornerButtonType::PollVotes);
}

void PinnedWidget::showAtPosition(
		Data::MessagePosition position,
		FullMsgId originId) {
	_inner->showAtPosition(
		position,
		{},
		_cornerButtons.doneJumpFrom(position.fullId, originId));
}

void PinnedWidget::updateAdaptiveLayout() {
	_topBarShadow->moveToLeft(
		controller()->adaptive().isOneColumn() ? 0 : st::lineWidth,
		_topBar->height());
}

not_null<Data::Thread*> PinnedWidget::thread() const {
	return _thread;
}

Dialogs::RowDescriptor PinnedWidget::activeChat() const {
	return {
		_thread,
		FullMsgId(_history->peer->id, ShowAtUnreadMsgId)
	};
}

QPixmap PinnedWidget::grabForShowAnimation(const Window::SectionSlideParams &params) {
	_topBar->updateControlsVisibility();
	updateSearchVisibility();
	if (params.withTopBarShadow) _topBarShadow->hide();
	auto result = Window::GrabForAnimation(this);
	if (params.withTopBarShadow) _topBarShadow->show();
	_translateBar->hide();
	return result;
}

void PinnedWidget::checkActivation() {
	_inner->checkActivation();
}

void PinnedWidget::doSetInnerFocus() {
	if (_composeSearch) {
		_composeSearch->setInnerFocus();
	} else {
		_inner->setFocus();
	}
}

bool PinnedWidget::showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) {
	if (auto logMemento = dynamic_cast<PinnedMemento*>(memento.get())) {
		if (logMemento->expired()) {
			return false;
		} else if (logMemento->getThread() == thread()
			|| logMemento->getThread()->migrateToOrMe() == thread()) {
			restoreState(logMemento);
			return true;
		}
	}
	return false;
}

void PinnedWidget::setInternalState(
		const QRect &geometry,
		not_null<PinnedMemento*> memento) {
	setGeometry(geometry);
	Ui::SendPendingMoveResizeEvents(this);
	restoreState(memento);
}

std::shared_ptr<Window::SectionMemento> PinnedWidget::createMemento() {
	auto result = std::make_shared<PinnedMemento>(
		thread(),
		MsgId(),
		_threadLifetime);
	saveState(result.get());
	return result;
}

auto PinnedWidget::createIdentityMemento()
-> std::shared_ptr<Window::SectionMemento> {
	return std::make_shared<PinnedMemento>(
		thread(),
		MsgId(),
		_threadLifetime);
}

bool PinnedWidget::showMessage(
		PeerId peerId,
		const Window::SectionShow &params,
		MsgId messageId) {
	return false; // We want 'Go to original' to work.
}

void PinnedWidget::saveState(not_null<PinnedMemento*> memento) {
	memento->setSearchState(saveSearchState());
	_inner->saveState(memento->list());
}

void PinnedWidget::restoreState(not_null<PinnedMemento*> memento) {
	if (const auto state = memento->searchState()) {
		searchInPinned(state);
	}
	_inner->restoreState(memento->list());
	if (const auto highlight = memento->getHighlightId()) {
		_inner->showAtPosition(Data::MessagePosition{
			.fullId = ((highlight > 0 || !_migratedPeer)
				? FullMsgId(_history->peer->id, highlight)
				: FullMsgId(_migratedPeer->id, -highlight)),
			.date = TimeId(0),
		}, { Window::SectionShow::Way::Forward, anim::type::instant });
	}
}

void PinnedWidget::resizeEvent(QResizeEvent *e) {
	if (!width() || !height()) {
		return;
	}
	recountChatWidth();
	updateControlsGeometry();
}

void PinnedWidget::recountChatWidth() {
	auto layout = (width() < st::adaptiveChatWideWidth)
		? Window::Adaptive::ChatLayout::Normal
		: Window::Adaptive::ChatLayout::Wide;
	controller()->adaptive().setChatLayout(layout);
}

void PinnedWidget::setMessagesCount(int count) {
	if (_messagesCount == count) {
		return;
	}
	_messagesCount = count;
	_topBar->setCustomTitle(
		tr::lng_pinned_messages_title(tr::now, lt_count, count));
	refreshClearButtonText();
}

void PinnedWidget::refreshClearButtonText() {
	const auto can = _history->peer->canPinMessages();
	_clearButton->setText(can
		? Ui::Text::Upper(tr::lng_pinned_unpin_all(
			tr::now,
			lt_count,
			std::max(_messagesCount, 1)))
		: tr::lng_pinned_hide_all(tr::now, tr::upper));
}

void PinnedWidget::updateControlsGeometry() {
	const auto contentWidth = width();

	const auto newScrollTop = _scroll->isHidden()
		? std::nullopt
		: base::make_optional(_scroll->scrollTop() + takeTopDelta());
	_topBar->resizeToWidth(contentWidth);
	// 顶栏已是浮动卡片，分隔线高度置 0；多处直接调用 show，不能只靠隐藏。
	_topBarShadow->resize(contentWidth, 0);

	const auto margin = st::historyComposeCapsuleMargin;
	const auto innerWidth = std::max(contentWidth - 2 * margin, 0);
	const auto bottom = height() - _clearButton->height() - 2 * margin;
	_clearButton->resizeToWidth(innerWidth);
	_clearButton->move(margin, bottom + margin);
	auto top = _topBar->height();
	auto bars = Ui::ChatBarStack();
	_translateBar->move(margin, top + bars.add(_translateBarHeight));
	_translateBar->resizeToWidth(innerWidth);
	top += bars.height();
	_bottomSkip = (_composeSearch
		? _composeSearch->height()
		: _clearButton->height()) + 2 * margin - margin / 2;
	const auto paddingChanged = _inner->setBottomPadding(_bottomSkip);
	const auto scrollHeight = std::max(0, height() - top);
	const auto scrollSize = QSize(contentWidth, scrollHeight);
	if (_scroll->size() != scrollSize || paddingChanged) {
		_skipScrollEvent = true;
		_scroll->resize(scrollSize);
		_inner->resizeToWidth(scrollSize.width(), _scroll->height());
		_skipScrollEvent = false;
	}
	_scroll->move(0, top);
	_scroll->setBarBottomInset(_bottomSkip);
	if (!_scroll->isHidden()) {
		if (newScrollTop) {
			_scroll->scrollToY(*newScrollTop);
		}
		updateInnerVisibleArea();
	}

	_cornerButtons.setBottomSkip(_bottomSkip);
	_cornerButtons.updatePositions();
}

void PinnedWidget::paintEvent(QPaintEvent *e) {
	if (animatingShow()) {
		SectionWidget::paintEvent(e);
		return;
	} else if (controller()->contentOverlapped(this, e)) {
		return;
	}

	const auto aboveHeight = _topBar->height();
	const auto bg = e->rect().intersected(
		QRect(0, aboveHeight, width(), height() - aboveHeight));
	Window::PaintSectionBackground(this, _theme.get(), this, bg);
}

void PinnedWidget::onScroll() {
	if (_skipScrollEvent) {
		return;
	}
	updateInnerVisibleArea();
}

void PinnedWidget::updateInnerVisibleArea() {
	const auto scrollTop = _scroll->scrollTop();
	_inner->setVisibleTopBottom(
		scrollTop,
		scrollTop + _scroll->height() - _bottomSkip);
	_cornerButtons.updateJumpDownVisibility();
	_cornerButtons.updateUnreadThingsVisibility();
}

void PinnedWidget::showAnimatedHook(
		const Window::SectionSlideParams &params) {
	_topBar->setAnimatingMode(true);
	if (params.withTopBarShadow) {
		_topBarShadow->show();
	}
}

void PinnedWidget::showFinishedHook() {
	_topBar->setAnimatingMode(false);
	_inner->showFinished();
	updateSearchVisibility();
}

void PinnedWidget::updateSearchVisibility() {
	if (_composeSearch && _composeSearch->listShown()) {
		_translateBar->hide();
	} else {
		_translateBar->show();
	}
	_topBarShadow->setVisible(!_composeSearch);
	_clearButton->setVisible(!_composeSearch);
	if (_composeSearch) {
		_composeSearch->raise();
	}
}

bool PinnedWidget::floatPlayerHandleWheelEvent(QEvent *e) {
	return _scroll->viewportEvent(e);
}

QRect PinnedWidget::floatPlayerAvailableRect() {
	return mapToGlobal(_scroll->geometry());
}

Context PinnedWidget::listContext() {
	return Context::Pinned;
}

bool PinnedWidget::listScrollTo(int top, bool syntetic) {
	top = std::clamp(top, 0, _scroll->scrollTopMax());
	if (_scroll->scrollTop() == top) {
		updateInnerVisibleArea();
		return false;
	}
	_scroll->scrollToY(top);
	return true;
}

void PinnedWidget::listCancelRequest() {
	if (_inner && !_inner->getSelectedIds().empty()) {
		clearSelected();
		return;
	}
	controller()->showBackFromStack();
}

void PinnedWidget::listDeleteRequest() {
	confirmDeleteSelected();
}

void PinnedWidget::listTryProcessKeyInput(not_null<QKeyEvent*> e) {
}

rpl::producer<Data::MessagesSlice> PinnedWidget::listSource(
		Data::MessagePosition aroundId,
		int limitBefore,
		int limitAfter) {
	const auto messageId = aroundId.fullId.msg
		? aroundId.fullId.msg
		: (ServerMaxMsgId - 1);

	return SharedMediaMergedViewer(
		&_thread->session(),
		SharedMediaMergedKey(
			SparseIdsMergedSlice::Key(
				_history->peer->id,
				_thread->topicRootId(),
				_thread->monoforumPeerId(),
				_migratedPeer ? _migratedPeer->id : 0,
				messageId),
			Storage::SharedMediaType::Pinned),
		limitBefore,
		limitAfter
	) | rpl::filter([=](const SparseIdsMergedSlice &slice) {
		const auto count = slice.fullCount();
		if (!count.has_value()) {
			return true;
		} else if (*count != 0) {
			setMessagesCount(*count);
			return true;
		} else {
			controller()->showBackFromStack();
			return false;
		}
	}) | rpl::map([=](SparseIdsMergedSlice &&slice) {
		auto result = Data::MessagesSlice();
		result.fullCount = slice.fullCount();
		result.skippedAfter = slice.skippedAfter();
		result.skippedBefore = slice.skippedBefore();
		const auto count = slice.size();
		result.ids.reserve(count);
		if (const auto msgId = slice.nearest(messageId)) {
			result.nearestToAround = *msgId;
		}
		for (auto i = 0; i != count; ++i) {
			result.ids.push_back(slice[i]);
		}
		return result;
	});
}

bool PinnedWidget::listAllowsMultiSelect() {
	return true;
}

bool PinnedWidget::listIsItemGoodForSelection(
		not_null<HistoryItem*> item) {
	return item->canBeSelected();
}

bool PinnedWidget::listIsLessInOrder(
		not_null<HistoryItem*> first,
		not_null<HistoryItem*> second) {
	return first->position() < second->position();
}

void PinnedWidget::listSelectionChanged(SelectedItems &&items) {
	HistoryView::TopBarWidget::SelectedState state;
	state.count = items.size();
	state.canSelectBetween = _inner->canSelectItemsBetween();
	auto forwardItems = HistoryItemsList();
	forwardItems.reserve(items.size());
	for (const auto &item : items) {
		if (item.canDelete) {
			++state.canDeleteCount;
		}
		if (item.canForward) {
			++state.canForwardCount;
		}
		if (const auto message = session().data().message(item.msgId)) {
			forwardItems.push_back(message);
		}
	}
	state.hideNoQuote = !forwardItems.empty()
		&& (ExtrasForward::isFullExtrasForwardNeeded(forwardItems.front())
			|| ExtrasForward::isExtrasForwardNeeded(forwardItems));
	_topBar->showSelected(state);
}

void PinnedWidget::listMarkReadTill(not_null<HistoryItem*> item) {
}

void PinnedWidget::listMarkContentsRead(
	const base::flat_set<not_null<HistoryItem*>> &items) {
}

MessagesBarData PinnedWidget::listMessagesBar(
		const std::vector<not_null<Element*>> &elements,
		bool markLastAsRead) {
	return {};
}

void PinnedWidget::listContentRefreshed() {
}

void PinnedWidget::listUpdateDateLink(
	ClickHandlerPtr &link,
	not_null<Element*> view) {
}

bool PinnedWidget::listElementHideReply(not_null<const Element*> view) {
	if (const auto reply = view->data()->Get<HistoryMessageReply>()) {
		return !reply->fields().manualQuote
			&& (reply->messageId() == _thread->topicRootId());
	}
	return false;
}

bool PinnedWidget::listElementShownUnread(not_null<const Element*> view) {
	return view->data()->unread(view->data()->history());
}

bool PinnedWidget::listIsGoodForAroundPosition(
		not_null<const Element*> view) {
	return view->data()->isRegular();
}

void PinnedWidget::listSendBotCommand(
	const QString &command,
	const FullMsgId &context) {
}

void PinnedWidget::listSearch(
		const QString &query,
		const FullMsgId &context) {
	const auto inChat = _history->peer->isUser()
		? Dialogs::Key()
		: Dialogs::Key(_history);
	controller()->searchMessages(query, inChat);
}

void PinnedWidget::listHandleViaClick(not_null<UserData*> bot) {
}

not_null<Ui::ChatTheme*> PinnedWidget::listChatTheme() {
	return _theme.get();
}

CopyRestrictionType PinnedWidget::listCopyRestrictionType(
		HistoryItem *item) {
	return CopyRestrictionTypeFor(_history->peer, item);
}

CopyRestrictionType PinnedWidget::listCopyMediaRestrictionType(
		not_null<HistoryItem*> item) {
	return CopyMediaRestrictionTypeFor(_history->peer, item);
}

CopyRestrictionType PinnedWidget::listSelectRestrictionType() {
	return SelectRestrictionTypeFor(_history->peer);
}

auto PinnedWidget::listAllowedReactionsValue()
-> rpl::producer<Data::AllowedReactions> {
	return Data::PeerAllowedReactionsValue(_history->peer);
}

void PinnedWidget::listShowPremiumToast(not_null<DocumentData*> document) {
}

void PinnedWidget::listOpenPhoto(
		not_null<PhotoData*> photo,
		FullMsgId context) {
	const auto draw = Data::CanSendAnyOf(
		_thread,
		Data::FilesSendRestrictions());
	controller()->openPhoto(photo, { .id = context, .showDrawButton = draw });
}

void PinnedWidget::listOpenDocument(
		not_null<DocumentData*> document,
		FullMsgId context,
		bool showInMediaView) {
	const auto draw = Data::CanSendAnyOf(
		_thread,
		Data::FilesSendRestrictions());
	controller()->openDocument(
		document,
		showInMediaView,
		{ .id = context, .showDrawButton = draw });
}

void PinnedWidget::listPaintEmpty(
	Painter &p,
	const Ui::ChatPaintContext &context) {
}

QString PinnedWidget::listElementAuthorRank(not_null<const Element*> view) {
	return {};
}

bool PinnedWidget::listElementHideTopicButton(
		not_null<const Element*> view) {
	return true;
}

History *PinnedWidget::listTranslateHistory() {
	return _history;
}

void PinnedWidget::listAddTranslatedItems(
	not_null<TranslateTracker*> tracker) {
}

Ui::ElasticScroll *PinnedWidget::listScrollArea() const {
	return _scroll.get();
}

bool PinnedWidget::listThanosEffectEnabled() const {
	return false;
}

void PinnedWidget::confirmDeleteSelected() {
	ConfirmDeleteSelectedItems(_inner);
}

void PinnedWidget::confirmForwardSelected() {
	ConfirmForwardSelectedItems(_inner);
}

void PinnedWidget::confirmForwardNoQuoteSelected() {
	ConfirmForwardNoQuoteSelectedItems(_inner);
}

void PinnedWidget::clearSelected() {
	_inner->cancelSelection();
}

} // namespace HistoryView
