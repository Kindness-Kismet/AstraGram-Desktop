/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_widget_internal.h"
#include "extras/ui/context_menu/downloaded_file_menu.h"

#include "extras/features/video_cover/video_cover.h"

#include "apiwrap.h"
#include "api/api_attached_stickers.h"
#include "api/api_peer_photo.h"
#include "api/api_polls.h"
#include "base/base_file_utilities.h"
#include "base/qt/qt_common_adapters.h"
#include "base/timer_rpl.h"
#include "lang/lang_keys.h"
#include "menu/menu_sponsored.h"
#include "boxes/premium_preview_box.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/core_screenshot_protection.h"
#include "core/file_utilities.h"
#include "core/mime_type.h"
#include "core/ui_integration.h"
#include "core/crash_reports.h"
#include "core/sandbox.h"
#include "core/shortcuts.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/tooltip.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/swipe_handler_data.h"
#include "ui/controls/ttl_media.h"
#include "ui/layers/layer_manager.h"
#include "ui/text/text_utilities.h"
#include "ui/chat/chat_style.h"
#include "ui/platform/ui_platform_utility.h"
#include "ui/platform/ui_platform_window_title.h"
#include "ui/toast/toast.h"
#include "ui/text/format_values.h"
#include "ui/item_text_options.h"
#include "ui/painter.h"
#include "ui/rect.h"
#include "ui/power_saving.h"
#include "ui/cached_round_corners.h"
#include "ui/gl/gl_window.h"
#include "ui/boxes/confirm_box.h"
#include "ui/ui_utility.h"
#include "info/info_memento.h"
#include "info/info_controller.h"
#include "info/statistics/info_statistics_widget.h"
#include "boxes/delete_messages_box.h"
#include "boxes/moderate_messages_box.h"
#include "boxes/report_messages_box.h"
#include "media/audio/media_audio.h"
#include "media/view/media_view_group_thumbs.h"
#include "media/view/media_view_pip.h"
#include "media/view/media_view_overlay_raster.h"
#include "media/view/media_view_overlay_opengl.h"
#include "media/view/media_view_overlay_rhi.h"
#include "media/view/media_view_playback_sponsored.h"
#include "media/view/media_view_video_stream.h"
#include "media/stories/media_stories_share.h"
#include "media/stories/media_stories_view.h"
#include "media/stories/media_stories_post.h"
#include "media/streaming/media_streaming_document.h"
#include "media/streaming/media_streaming_player.h"
#include "media/player/media_player_instance.h"
#include "history/history.h"
#include "history/history_item_helpers.h"
#include "history/view/media/history_view_media.h"
#include "history/view/media/history_view_media_common.h"
#include "history/view/history_view_group_call_bar.h"
#include "history/view/reactions/history_view_reactions_selector.h"
#include "data/components/sponsored_messages.h"
#include "data/data_group_call.h"
#include "data/data_session.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_user.h"
#include "data/data_media_rotation.h"
#include "data/data_peer_values.h"
#include "data/data_photo_media.h"
#include "data/data_document_media.h"
#include "data/data_document_resolver.h"
#include "data/data_file_click_handler.h"
#include "data/data_download_manager.h"
#include "data/data_poll.h"
#include "window/themes/window_theme_preview.h"
#include "window/window_peer_menu.h"
#include "window/window_controller.h"
#include "base/platform/base_platform_haptic.h"
#include "base/platform/base_platform_info.h"
#include "base/power_save_blocker.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "base/qt_signal_producer.h"
#include "base/event_filter.h"
#include "main/main_account.h"
#include "main/main_domain.h" // Domain::activeSessionValue.
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "layout/layout_document_generic_preview.h"
#include "ui/controls/file_preview.h"
#include "platform/platform_file_utilities.h"
#include "platform/platform_overlay_widget.h"
#include "platform/platform_specific.h"
#include "storage/file_download.h"
#include "storage/storage_account.h"
#include "styles/style_chat_style.h"
#include "styles/style_media_view.h"
#include "styles/style_calls.h"
#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_ttl_media.h"
#include "platform/platform_text_recognition.h"

#include <QGraphicsOpacityEffect>

#ifdef Q_OS_MACOS
#include "platform/mac/touchbar/mac_touchbar_media_view.h"
#endif // Q_OS_MACOS

#include <QtWidgets/QApplication>
#include <QtCore/QBuffer>
#include <QtGui/QGuiApplication>
#include <QtGui/QNativeGestureEvent>
#include <QtGui/QPainterPathStroker>
#include <QtGui/QWindow>
#include <QtGui/QScreen>

#include <kurlmimedata.h>

// AyuGram includes
#include "extras/extras_settings.h"
#include "extras/extras_state.h"
#include "extras/features/media_viewer/viewer_host.h"
#include "extras/features/media_viewer/viewer_layout.h"
#include "extras/features/streamer_mode/streamer_mode.h"
#include "history/history_item_components.h"
#include "ui/empty_userpic.h"
#include "styles/style_extras_styles.h"


namespace Media {
namespace View {
namespace {

// Windows 上查看器的背景模糊和开合动画按 OpenGL 调校，有 OpenGL 时不走 RHI。
[[nodiscard]] Ui::GL::Backend ChooseViewerBackend(
		Ui::GL::Capabilities capabilities) {
	const auto result = Ui::GL::ChooseBackendDefault(capabilities);
	if (!Platform::IsWindows() || result != Ui::GL::Backend::QRhi) {
		return result;
	}
	return Ui::GL::CheckOpenGLCapabilities().supported
		? Ui::GL::Backend::OpenGL
		: result;
}

[[nodiscard]] bool InstantViewMediaItemMatches(
		const HistoryMessageMediaForInstantView::Item &item,
		PhotoData *photo,
		DocumentData *document) {
	if (const auto itemPhoto = std::get_if<PhotoData*>(&item)) {
		return *itemPhoto == photo;
	} else if (const auto itemDocument = std::get_if<DocumentData*>(&item)) {
		return *itemDocument == document;
	}
	return false;
}

[[nodiscard]] std::optional<TextWithEntities> InstantViewMediaCaption(
		HistoryItem *message,
		PhotoData *photo,
		DocumentData *document) {
	if (!message || (!photo && !document)) {
		return std::nullopt;
	}
	const auto media = message->Get<HistoryMessageMediaForInstantView>();
	if (!media) {
		return std::nullopt;
	}
	for (auto i = size_t(); i != media->items.size(); ++i) {
		if (InstantViewMediaItemMatches(media->items[i], photo, document)) {
			return (i < media->captions.size())
				? media->captions[i]
				: TextWithEntities();
		}
	}
	return std::nullopt;
}

constexpr auto kPreloadCount = 3;
// Preload X message ids before and after current.
constexpr auto kIdsLimit = 48;

// Preload next messages if we went further from current than that.
constexpr auto kIdsPreloadAfter = 28;

constexpr auto kStoriesControlsOpacity = 1.;
constexpr auto kStorySavePromoDuration = 3 * crl::time(1000);

[[nodiscard]] Core::WindowPosition DefaultPosition() {
	const auto moncrc = [&] {
		if (const auto active = Core::App().activeWindow()) {
			const auto widget = active->widget();
			if (const auto screen = widget->screen()) {
				return Platform::ScreenNameChecksum(screen->name());
			}
		}
		return Core::App().settings().windowPosition().moncrc;
	}();
	return {
		.moncrc = moncrc,
		.scale = cScale(),
		.x = st::mediaviewDefaultLeft,
		.y = st::mediaviewDefaultTop,
		.w = st::mediaviewDefaultWidth,
		.h = st::mediaviewDefaultHeight,
	};
}

// 宿主缩放后等它完成布局再重新截取背景。
constexpr auto kBackdropRefreshDelay = crl::time(100);

// 窗口内开合动画：从 92% 大小淡入、淡出到 92%，进度过四成后才显示控件。
constexpr auto kShowScale = 0.92;

[[nodiscard]] QImage PrepareStaticImage(Images::ReadArgs &&args) {
	auto read = Images::Read(std::move(args));
	return (read.image.width() > kMaxDisplayImageSize
		|| read.image.height() > kMaxDisplayImageSize)
		? read.image.scaled(
			kMaxDisplayImageSize,
			kMaxDisplayImageSize,
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation)
		: read.image;
}

[[nodiscard]] bool IsSemitransparent(const QImage &image) {
	if (image.isNull()) {
		return true;
	} else if (!image.hasAlphaChannel()) {
		return false;
	}
	Assert(image.format() == QImage::Format_ARGB32_Premultiplied);
	constexpr auto kAlphaMask = 0xFF000000;
	auto ints = reinterpret_cast<const uint32*>(image.bits());
	const auto add = (image.bytesPerLine() / 4) - image.width();
	for (auto y = 0; y != image.height(); ++y) {
		for (auto till = ints + image.width(); ints != till; ++ints) {
			if ((*ints & kAlphaMask) != kAlphaMask) {
				return true;
			}
		}
		ints += add;
	}
	return false;
}

[[nodiscard]] bool IsPollAnswerMediaItem(
		not_null<PollData*> poll,
		const WebPageCollage::Item &item) {
	return ranges::any_of(poll->answers, [&](const PollAnswer &answer) {
		const auto candidate = PollAnswerMediaItem(answer);
		return candidate && (*candidate == item);
	});
}

[[nodiscard]] std::optional<WebPageCollage> PollAnswersCollage(
		not_null<PollData*> poll) {
	auto result = WebPageCollage();
	for (const auto &answer : poll->answers) {
		if (const auto item = PollAnswerMediaItem(answer)) {
			result.items.push_back(*item);
		}
	}
	return result.items.empty()
		? std::nullopt
		: std::make_optional(std::move(result));
}

} // namespace

struct OverlayWidget::SharedMedia {
	SharedMedia(SharedMediaKey key) : key(key) {
	}

	SharedMediaKey key;
	rpl::lifetime lifetime;
};

struct OverlayWidget::UserPhotos {
	UserPhotos(UserPhotosKey key) : key(key) {
	}

	UserPhotosKey key;
	rpl::lifetime lifetime;
};

struct OverlayWidget::InstantViewMedia {
	InstantViewMedia(HistoryItem *item, InstantViewItem key)
	: item(item)
	, key(std::move(key)) {
	}

	HistoryItem *item = nullptr;
	InstantViewItem key;
};

struct OverlayWidget::Collage {
	Collage(CollageKey key) : key(key) {
	}

	CollageKey key;
};

struct OverlayWidget::ItemContext {
	not_null<HistoryItem*> item;
	MsgId topicRootId = 0;
	PeerId monoforumPeerId = 0;
};

struct OverlayWidget::StoriesContext {
	not_null<PeerData*> peer;
	StoryId id = 0;
	Data::StoriesContext within;
};

class OverlayWidget::Show final : public ChatHelpers::Show {
public:
	explicit Show(not_null<OverlayWidget*> widget) : _widget(widget) {
	}

	void activate() override {
		if (!_widget->isHidden()) {
			_widget->activate();
		}
	}

	void showOrHideBoxOrLayer(
			std::variant<
				v::null_t,
				object_ptr<Ui::BoxContent>,
				std::unique_ptr<Ui::LayerWidget>> &&layer,
			Ui::LayerOptions options,
			anim::type animated) const override {
		_widget->_layerBg->uiShow()->showOrHideBoxOrLayer(
			std::move(layer),
			options,
			anim::type::normal);
		_widget->_layerBg->raise();
	}
	not_null<QWidget*> toastParent() const override {
		return _widget->_body;
	}
	bool valid() const override {
		return _widget->_session || _widget->_storiesSession;
	}
	operator bool() const override {
		return valid();
	}

	Main::Session &session() const override {
		Expects(_widget->_session || _widget->_storiesSession);

		return _widget->_session
			? *_widget->_session
			: *_widget->_storiesSession;
	}
	bool paused(ChatHelpers::PauseReason reason) const override {
		if (_widget->isHidden()
			|| (!_widget->_fullscreen
				&& !_widget->isActive())) {
			return true;
		} else if (reason < ChatHelpers::PauseReason::Layer
			&& _widget->_layerBg->topShownLayer() != nullptr) {
			return true;
		}
		return false;
	}
	rpl::producer<> pauseChanged() const override {
		return rpl::never<>();
	}

	rpl::producer<bool> adjustShadowLeft() const override {
		return rpl::single(false);
	}
	SendMenu::Details sendMenuDetails() const override {
		return { SendMenu::Type::SilentOnly };
	}

	Window::SessionController *resolveWindow() const override {
		return _widget->findWindow();
	}

	bool showMediaPreview(
			Data::FileOrigin origin,
			not_null<DocumentData*> document) const override {
		return false; // #TODO stories
	}
	bool showMediaPreview(
			Data::FileOrigin origin,
			not_null<PhotoData*> photo) const override {
		return false; // #TODO stories
	}

	void processChosenSticker(
			ChatHelpers::FileChosen &&chosen) const override {
		_widget->_storiesStickerOrEmojiChosen.fire(std::move(chosen));
	}

private:
	not_null<OverlayWidget*> _widget;

};

OverlayWidget::OverlayWidget()
: _wrap(std::make_unique<Ui::GL::Window>(
	ChooseViewerBackend,
	Ui::GL::Window::Translucent::Yes))
, _window(_wrap->window())
, _helper(Platform::CreateOverlayWidgetHelper(_window.get(), [=](bool maximized) {
	toggleFullScreen(maximized);
}))
, _body(Ui::CreateChild<Ui::RpWidget>(_wrap->widget()))
, _titleBugWorkaround(std::make_unique<Ui::RpWidget>(_wrap->widget()))
, _surface(
	Ui::GL::CreateSurface(_body, chooseRenderer(_wrap->backend())))
, _widget(_surface->rpWidget())
, _storyAreaLayer(std::make_unique<Ui::RpWidget>(_body))
, _storyCaptionLayer(std::make_unique<Ui::RpWidget>(_body))
, _fullscreen(Core::App().settings().mediaViewPosition().maximized == 2)
, _windowed(Core::App().settings().mediaViewPosition().maximized == 0)
, _quality(Core::App().settings().videoQuality())
, _layerBg(std::make_unique<Ui::LayerManager>(_body))
, _docDownload(_body, tr::lng_media_download(tr::now), st::mediaviewFileLink)
, _docSaveAs(_body, tr::lng_mediaview_save_as(tr::now), st::mediaviewFileLink)
, _docCancel(_body, tr::lng_cancel(tr::now), st::mediaviewFileLink)
, _radial([=](crl::time now) { return radialAnimationCallback(now); })
, _lastAction(-st::mediaviewDeltaFromLastAction, -st::mediaviewDeltaFromLastAction)
, _stateAnimation([=](crl::time now) { return stateAnimationCallback(now); })
, _speedBoostTicker([=] {
	updateSpeedBoost();
	return isSpeedBoostShown();
}) {
	_layerBg->setStyleOverrides(&st::groupCallBox, &st::groupCallLayerBox);
	setupStoryCaptionLayer();
	_layerBg->setHideByBackgroundClick(true);
	_layerBg->layerShownValue(
	) | rpl::filter(rpl::mappers::_1) | rpl::on_next([=] {
		_layerBg->raise();
	}, lifetime());

	_recognition.setSources(&_recognitionResult, &_staticContent);
	_translation = std::make_unique<RecognitionTranslation>(
		_recognitionResult,
		_recognition,
		_staticContent);

	CrashReports::SetAnnotation("OpenGL Renderer", "[not-initialized]");

	Lang::Updated(
	) | rpl::on_next([=] {
		refreshLang();
	}, lifetime());

	_lastPositiveVolume = (Core::App().settings().videoVolume() > 0.)
		? Core::App().settings().videoVolume()
		: Core::Settings::kDefaultVolume;

	_saveMsgTimer.setCallback([=, delay = st::mediaviewSaveMsgHiding] {
		_saveMsgAnimation.start([=] { updateSaveMsg(); }, 1., 0., delay);
	});

	_ttlTimer.setCallback([=] {
		updateControls();
		_widget->update();
	});

	_chapterTimer.setCallback([=, delay = st::mediaviewChapterHiding] {
		_chapterAnimation.start([=] { updateChapter(); }, 1., 0., delay);
	});

	_speedBoostHoldTimer.setCallback([=] {
		startSpeedBoost();
	});

	_closeByClickTimer.setCallback([=] { close(); });

	_frameStepThrottle.setCallback([=] {
		flushPendingFrameStep();
	});

	_docRectImage = QImage(
		st::mediaviewFileSize * style::DevicePixelRatio(),
		QImage::Format_ARGB32_Premultiplied);
	_docRectImage.setDevicePixelRatio(style::DevicePixelRatio());

	Shortcuts::Requests(
	) | rpl::on_next([=](not_null<Shortcuts::Request*> request) {
		request->check(
			Shortcuts::Command::MediaViewerFullscreen
		) && request->handle([=] {
			if (_streamed) {
				playbackToggleFullScreen();
				return true;
			}
			return false;
		});
	}, lifetime());

	setupWindow();

	const auto mousePosition = [](not_null<QEvent*> e) {
		return static_cast<QMouseEvent*>(e.get())->pos();
	};
	const auto mouseButton = [](not_null<QEvent*> e) {
		return static_cast<QMouseEvent*>(e.get())->button();
	};
	base::install_event_filter(_window, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::Move) {
			const auto position = static_cast<QMoveEvent*>(e.get())->pos();
			DEBUG_LOG(("Viewer Pos: Moved to %1, %2")
				.arg(position.x())
				.arg(position.y()));
			// Native maximize moves before state change, don't save that geometry.
			if (!_windowed) {
				moveToScreen(true);
			} else if (!Platform::IsWindows()
				|| !Ui::Platform::IsMaximizedNatively(_window)) {
				savePosition();
			}
		} else if (type == QEvent::Resize) {
			const auto size = static_cast<QResizeEvent*>(e.get())->size();
			DEBUG_LOG(("Viewer Pos: Resized to %1, %2")
				.arg(size.width())
				.arg(size.height()));
			if (_windowed
				&& (!Platform::IsWindows()
					|| !Ui::Platform::IsMaximizedNatively(_window))) {
				savePosition();
			}
		} else if (type == QEvent::Close
			&& !Core::Sandbox::Instance().isSavingSession()
			&& !Core::Quitting()) {
			e->ignore();
			close();
			return base::EventFilterResult::Cancel;
		} else if (type == QEvent::ThemeChange && Platform::IsLinux()) {
			_window->setWindowIcon(Window::CreateIcon(_session));
		} else if (type == QEvent::ContextMenu) {
			const auto event = static_cast<QContextMenuEvent*>(e.get());
			const auto mouse = (event->reason() == QContextMenuEvent::Mouse);
			const auto position = mouse
				? std::make_optional(_widget->mapFrom(_window, event->pos()))
				: std::nullopt;
			if (handleContextMenu(position)) {
				return base::EventFilterResult::Cancel;
			}
		} else if (type == QEvent::KeyPress) {
			handleKeyPress(static_cast<QKeyEvent*>(e.get()));
		} else if (type == QEvent::KeyRelease) {
			handleKeyRelease(static_cast<QKeyEvent*>(e.get()));
		} else if (e->type() == QEvent::WindowStateChange) {
			const auto state = window()->windowState();
			if (_viewerHost) {
				// 窗口内模式不单独最小化，恢复后连同宿主一起最小化。
				if (state & Qt::WindowMinimized) {
					InvokeQueued(_window, [=] {
						_window->setWindowState(
							_window->windowState() & ~Qt::WindowMinimized);
						if (_viewerHost) {
							_viewerHost->minimizeHost();
						}
					});
				} else if (!(state & Qt::WindowFullScreen)) {
					// 窗口内模式依赖全屏窗口，被系统还原时重新铺满。
					InvokeQueued(_window, [=] {
						if (_viewerHost && !isHidden()) {
							_window->showFullScreen();
							updateGeometryToHost();
						}
					});
				}
			} else if (state == Qt::WindowMinimized || Platform::IsMac()) {
			} else if (state == Qt::WindowMaximized) {
				if (_fullscreen || _windowed) {
					_fullscreen = _windowed = false;
					savePosition();
					if constexpr (Platform::IsWindows()) {
						// Aero Snap maximizes inside move loop, convert to full screen after.
						InvokeQueued(_window, [=] {
							if (!_fullscreen
								&& !_windowed
								&& _window->isMaximized()) {
								_helper->clearState();
								_fullscreen = true;
								_restoreFromSystemNormal = true;
								_window->showFullScreen();
								savePosition();
								_helper->clearState();
							}
						});
					}
				}
			} else if (_fullscreen || _windowed) {
			} else if (state == Qt::WindowFullScreen) {
				_fullscreen = true;
				savePosition();
			} else {
				_windowed = true;
				savePosition();
			}
		}
		return base::EventFilterResult::Continue;
	});
	base::install_event_filter(_body, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::Resize) {
			updateSurfaceGeometry();
			updateControlsGeometry();
		} else if (type == QEvent::MouseButtonDblClick
			&& _viewerHost
			&& mouseButton(e) == Qt::LeftButton
			&& mousePosition(e).y() <= st::mediaviewTitleButton.height
			&& !topBarControlAt(mousePosition(e))) {
			// 窗口内模式的窗口始终全屏，顶部双击不走系统的全屏切换。
			toggleFullScreen(!_fullscreen);
			return base::EventFilterResult::Cancel;
		} else if (type == QEvent::ContextMenu && _embeddedHost) {
			const auto event = static_cast<QContextMenuEvent*>(e.get());
			const auto position = (event->reason() == QContextMenuEvent::Mouse)
				? std::make_optional(_widget->mapFromGlobal(event->globalPos()))
				: std::nullopt;
			if (handleContextMenu(position)) {
				event->accept();
				return base::EventFilterResult::Cancel;
			}
		}
		return base::EventFilterResult::Continue;
	});
	_wrap->widget()->sizeValue(
	) | rpl::on_next([=](QSize size) {
		// Somehow Windows 11 knows the geometry of first widget below
		// the semi-native title control widgets and it uses
		// it's geometry to show the snap grid popup around it when
		// you put the mouse over the Maximize button. In the 4.6.4 beta
		// the first widget was `_widget`, so the popup was shown
		// either above the window or, if not enough space above, below
		// the whole window, you couldn't even put the mouse on it.
		//
		// So now here is this weird workaround that places our
		// `_titleBugWorkaround` widget as the first one under the title
		// controls and the system shows the popup around its geometry,
		// so we set it's height to the title controls height
		// and everything works as expected.
		//
		// This doesn't make sense. But it works. :shrug:
		_titleBugWorkaround->setGeometry(
			{ 0, 0, size.width(), st::mediaviewTitleButton.height });

		updateBodyGeometry();
	}, _body->lifetime());

	// 沿用上游层级：绕过控件排在内容容器之下。
	_titleBugWorkaround->stackUnder(_body);

	base::install_event_filter(_widget, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::Leave) {
			if (_over != Over::None) {
				updateOverState(Over::None);
			}
		} else if (type == QEvent::MouseButtonPress) {
			handleMousePress(mousePosition(e), mouseButton(e));
		} else if (type == QEvent::MouseButtonRelease) {
			handleMouseRelease(mousePosition(e), mouseButton(e));
		} else if (type == QEvent::MouseMove) {
			handleMouseMove(mousePosition(e));
		} else if (type == QEvent::MouseButtonDblClick) {
			if (handleDoubleClick(mousePosition(e), mouseButton(e))) {
				return base::EventFilterResult::Cancel;
			} else {
				handleMousePress(mousePosition(e), mouseButton(e));
			}
		} else if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel) {
			if (handleTouchEvent(static_cast<QTouchEvent*>(e.get()))) {
				return base::EventFilterResult::Cancel;
			}
		} else if (type == QEvent::Wheel) {
			handleWheelEvent(static_cast<QWheelEvent*>(e.get()));
		} else if (type == QEvent::NativeGesture) {
			if (handleNativeGesture(static_cast<QNativeGestureEvent*>(e.get()))) {
				return base::EventFilterResult::Cancel;
			}
		}
		return base::EventFilterResult::Continue;
	});
	setupSwipeNavigation();
	_helper->mouseEvents(
	) | rpl::on_next([=](not_null<QMouseEvent*> e) {
		if (_helper->skipTitleHitTest(e->windowPos().toPoint())) {
			return;
		}
		const auto type = e->type();
		const auto position = e->pos();
		if (type == QEvent::MouseButtonPress) {
			handleMousePress(position, e->button());
		} else if (type == QEvent::MouseButtonRelease) {
			handleMouseRelease(position, e->button());
		} else if (type == QEvent::MouseMove) {
			handleMouseMove(position);
		} else if (type == QEvent::MouseButtonDblClick) {
			if (!handleDoubleClick(position, e->button())) {
				handleMousePress(position, e->button());
			}
		}
	}, lifetime());
	_topShadowRight = _helper->controlsSideRightValue();
	_topShadowRight.changes(
	) | rpl::on_next([=] {
		updateControlsGeometry();
		update();
	}, lifetime());

	_helper->topNotchSkipValue(
	) | rpl::on_next([=](int notch) {
		if (_topNotchSize != notch) {
			_topNotchSize = notch;
			if (_fullscreen) {
				updateControlsGeometry();
			}
		}
	}, lifetime());

	_window->setTitle(tr::lng_mediaview_title(tr::now));
	_window->setObjectName(u"media.viewer"_q);
	_body->setObjectName(u"media.viewerBody"_q);
	_window->setTitleStyle(st::mediaviewTitle);

	if constexpr (Platform::IsMac()) {
		// Without Qt::Tool starting with Qt 5.15.1 this widget
		// when being opened from a fullscreen main window was
		// opening not as overlay over the main window, but as
		// a separate fullscreen window with a separate space.
		_window->setWindowFlags(Qt::FramelessWindowHint | Qt::Tool);
	}
	_widget->setMouseTracking(true);

	// 原生窗口重建和同一窗口的保护理由变化时，重新合并媒体保护。
	rpl::combine(
		_window->winIdValue(),
		Core::App().screenshotProtection().activeValue(_window)
	) | rpl::on_next([=](WId, bool) {
		applyScreenshotProtection();
	}, lifetime());

	_window->screenValue(
	) | rpl::skip(1) | rpl::on_next([=](not_null<QScreen*> screen) {
		handleScreenChanged(screen);
	}, lifetime());
	subscribeToScreenGeometry();
	updateGeometry();
	updateControlsGeometry();

#ifdef Q_OS_MACOS
	TouchBar::SetupMediaViewTouchBar(
		_window->winId(),
		tr::lng_mediaview_title(tr::now),
		static_cast<PlaybackControls::Delegate*>(this),
		_touchbarTrackState.events(),
		_touchbarDisplay.events(),
		_touchbarFullscreenToggled.events());
#endif // Q_OS_MACOS

	using namespace rpl::mappers;
	rpl::combine(
		Core::App().calls().currentCallValue(),
		Core::App().calls().currentGroupCallValue(),
		_1 || _2
	) | rpl::on_next([=](bool call) {
		if (!_streamed
			|| !_document
			|| (_document->isAnimation() && !_document->isVideoMessage())) {
			return;
		} else if (call) {
			playbackPauseOnCall();
		} else {
			playbackResumeOnCall();
		}
	}, lifetime());

	_widget->setAttribute(Qt::WA_AcceptTouchEvents);
	_touchTimer.setCallback([=] { handleTouchTimer(); });

	_controlsHideTimer.setCallback([=] { hideControls(); });
	_backdropRefreshTimer.setCallback([=] { refreshBackdrop(); });
	_helper->controlsActivations(
	) | rpl::on_next([=] {
		activateControls();
	}, lifetime());

	_docDownload->addClickHandler([=] { downloadMedia(); });
	_docSaveAs->addClickHandler([=] { saveAs(); });
	_docCancel->addClickHandler([=] { saveCancel(); });

	orderWidgets();
}

void OverlayWidget::showSaveMsgToast(const QString &path, auto phrase) {
	showSaveMsgToastWith(
		path,
		phrase(
			tr::now,
			lt_downloads,
			tr::link(
				tr::lng_mediaview_downloads(tr::now),
				"internal:show_saved_message"),
			tr::marked),
		st::mediaviewSaveMsgShown);
}

void OverlayWidget::showSaveMsgToastWith(
		const QString &path,
		const TextWithEntities &text,
		crl::time duration) {
	_saveMsgFilename = path;
	_saveMsgText.setMarkedText(st::mediaviewSaveMsgStyle, text);
	const auto w = _saveMsgText.maxWidth()
		+ st::mediaviewSaveMsgPadding.left()
		+ st::mediaviewSaveMsgPadding.right();
	const auto h = st::mediaviewSaveMsgStyle.font->height
		+ st::mediaviewSaveMsgPadding.top()
		+ st::mediaviewSaveMsgPadding.bottom();
	_saveMsg = QRect(
		(width() - w) / 2,
		_minUsedTop + (_maxUsedHeight - h) / 2,
		w,
		h);
	const auto callback = [=](float64 value) {
		updateSaveMsg();
		if (!_saveMsgAnimation.animating()) {
			_saveMsgTimer.callOnce(duration);
		}
	};
	const auto animDuration = st::mediaviewSaveMsgShowing;
	_saveMsgAnimation.start(callback, 0., 1., animDuration);
	updateSaveMsg();
}

void OverlayWidget::orderWidgets() {
	_helper->orderWidgets();
}

void OverlayWidget::setupWindow() {
	_window->setBodyTitleArea([=](QPoint bodyPoint) {
		using Flag = Ui::WindowTitleHitTestFlag;
		Ui::WindowTitleHitTestFlags result;
		const auto widgetPoint = _widget->mapFrom(_wrap->widget(), bodyPoint);
		if (!_body->rect().contains(widgetPoint)
			|| _helper->skipTitleHitTest(_widget->mapTo(_window, widgetPoint))) {
			return result;
		}
		if (widgetPoint.y() <= st::mediaviewTitleButton.height
			&& !topBarControlAt(widgetPoint)) {
			result |= Flag::Menu | Flag::FullScreen;
		}
		const auto inControls = ((_over != Over::None) && (_over != Over::Video));
		if (inControls
			|| (_streamed
				&& _streamed->controls
				&& _streamed->controls->dragging())) {
		} else if ((_w > width() || _h > _maxUsedHeight)
				&& (widgetPoint.y() > st::mediaviewHeaderTop)
				&& QRect(_x, _y, _w, _h).contains(widgetPoint)) {
		} else if (_stories && _stories->ignoreWindowMove(widgetPoint)) {
		} else if (_sponsoredButton
			&& _sponsoredButton->geometry().contains(widgetPoint)) {
		} else if (recognitionPositionAt(widgetPoint).item >= 0) {
		} else if (_windowed
			&& !(_speedBoostActive && _speedBoostFromMouse)) {
			result |= Flag::Move;
		}
		return result;
	});

	_window->setAttribute(Qt::WA_NoSystemBackground, true);
	_window->setAttribute(Qt::WA_TranslucentBackground, true);
	_window->paintRequest() | rpl::on_next([=](QRect clip) {
		if (_viewerHost) {
			QPainter painter(_window.get());
			painter.setCompositionMode(QPainter::CompositionMode_Source);
			painter.fillRect(clip, Qt::transparent);
		}
	}, lifetime());

	// System maximize means full screen here, system restore leaves it.
	_window->systemCommandRequests(
	) | rpl::on_next([=](not_null<Ui::Platform::SystemCommandRequest*> r) {
		using Command = Ui::Platform::SystemCommand;
		if (r->command == Command::Maximize && !_fullscreen) {
			r->handled = true;
			toggleFullScreen(true);
		} else if (r->command == Command::Restore && _fullscreen) {
			r->handled = true;
			toggleFullScreen(false);
		}
	}, lifetime());

	_window->setMinimumSize(
		{ st::mediaviewMinWidth, st::mediaviewMinHeight });

	_window->shownValue(
	) | rpl::on_next([=](bool shown) {
		toggleApplicationEventFilter(shown);
		if (!shown) {
			if (!_retireProtectedWindow) {
				clearAfterHide();
			}
		} else {
			const auto geometry = _window->geometry();
			const auto screenList = QGuiApplication::screens();
			DEBUG_LOG(("Viewer Pos: Shown, geometry: %1, %2, %3, %4, screen number: %5")
				.arg(geometry.x())
				.arg(geometry.y())
				.arg(geometry.width())
				.arg(geometry.height())
				.arg(screenList.indexOf(_window->screen())));
			moveToScreen();
		}
	}, lifetime());
}

void OverlayWidget::refreshLang() {
	InvokeQueued(_widget, [=] { updateThemePreviewGeometry(); });
}

void OverlayWidget::moveToScreen(bool inMove) {
	if (_embeddedHost) {
		updateBodyGeometry();
		return;
	}
	if (_viewerHost) {
		if (!isHidden()) {
			updateGeometryToHost();
		}
		return;
	} else if (!_fullscreen || _wasWindowedMode) {
		return;
	}
	const auto applicationWindow = Core::App().activeWindow()
		? Core::App().activeWindow()->widget().get()
		: nullptr;
	const auto activeWindowScreen = applicationWindow
		? applicationWindow->screen()
		: nullptr;
	const auto myScreen = _window->screen();
	if (activeWindowScreen && myScreen != activeWindowScreen) {
		const auto screenList = QGuiApplication::screens();
		DEBUG_LOG(("Viewer Pos: Currently on screen %1, moving to screen %2")
			.arg(screenList.indexOf(myScreen))
			.arg(screenList.indexOf(activeWindowScreen)));
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		_window->setScreen(activeWindowScreen);
#else // Qt >= 6.0.0
		_window->createWinId();
		window()->setScreen(activeWindowScreen);
#endif // Qt < 6.0.0
		DEBUG_LOG(("Viewer Pos: New actual screen: %1")
			.arg(screenList.indexOf(_window->screen())));
	}
	updateGeometry(inMove);
}

void OverlayWidget::initFullScreen() {
	if (_fullscreenInited) {
		return;
	}
	_fullscreenInited = true;
	switch (Core::App().settings().mediaViewPosition().maximized) {
	case 2:
		_fullscreen = true;
		_windowed = false;
		break;
	case 1:
		_fullscreen = Platform::IsMac();
		_windowed = false;
		break;
	}
}

void OverlayWidget::initNormalGeometry() {
	if (_normalGeometryInited) {
		return;
	}
	_normalGeometryInited = true;
	const auto saved = Core::App().settings().mediaViewPosition();
	const auto adjusted = Core::AdjustToScale(saved, u"Viewer"_q);
	const auto initial = DefaultPosition();
	_normalGeometry = Window::CountInitialGeometry(
		_window,
		adjusted,
		initial,
		{ st::mediaviewMinWidth, st::mediaviewMinHeight },
		u"Viewer"_q);
}

void OverlayWidget::savePosition() {
	if (isHidden()
		|| isMinimized()
		|| !_normalGeometryInited
		|| _viewerHost
		|| _embeddedHost) {
		return;
	}
	const auto &savedPosition = Core::App().settings().mediaViewPosition();
	auto realPosition = savedPosition;
	if (_fullscreen) {
		realPosition.maximized = 2;
		realPosition.moncrc = 0;
		DEBUG_LOG(("Viewer Pos: Saving fullscreen position."));
	} else if (!_windowed) {
		realPosition.maximized = 1;
		realPosition.moncrc = 0;
		DEBUG_LOG(("Viewer Pos: Saving maximized position."));
	} else if (!_wasWindowedMode) {
		return;
	} else {
		auto r = _normalGeometry = _window->body()->mapToGlobal(
			_window->body()->rect());
		realPosition.x = r.x();
		realPosition.y = r.y();
		realPosition.w = r.width();
		realPosition.h = r.height();
		realPosition.scale = cScale();
		realPosition.maximized = 0;
		realPosition.moncrc = 0;
		DEBUG_LOG(("Viewer Pos: "
			"Saving non-maximized position: %1, %2, %3, %4"
			).arg(realPosition.x
			).arg(realPosition.y
			).arg(realPosition.w
			).arg(realPosition.h));
	}
	realPosition = Window::PositionWithScreen(
		realPosition,
		_window,
		{ st::mediaviewMinWidth, st::mediaviewMinHeight },
		u"Viewer"_q);
	if (realPosition.w >= st::mediaviewMinWidth
		&& realPosition.h >= st::mediaviewMinHeight
		&& realPosition != savedPosition) {
		DEBUG_LOG(("Viewer Pos: "
			"Writing: %1, %2, %3, %4 (scale %5%, maximized %6)")
			.arg(realPosition.x)
			.arg(realPosition.y)
			.arg(realPosition.w)
			.arg(realPosition.h)
			.arg(realPosition.scale)
			.arg(Logs::b(realPosition.maximized)));
		Core::App().settings().setMediaViewPosition(realPosition);
		Core::App().saveSettingsDelayed();
	}
}

void OverlayWidget::updateGeometry(bool inMove) {
	initFullScreen();
	if (_embeddedHost) {
		updateBodyGeometry();
		return;
	}
	if (_viewerHost) {
		updateGeometryToHost();
		return;
	}
	if (_fullscreen) {
		updateGeometryToScreen(inMove);
	} else if (_windowed && _normalGeometryInited) {
		const auto setGeometry = [=](QRect geometry) {
			DEBUG_LOG(("Viewer Pos: Setting %1, %2, %3, %4")
				.arg(geometry.x())
				.arg(geometry.y())
				.arg(geometry.width())
				.arg(geometry.height()));
			_window->setGeometry(geometry);
		};
		const auto geometry = _normalGeometry;
		setGeometry(geometry);
		if constexpr (Platform::IsMac()) {
			// Either macOS or Qt immediately overwrite the geometry for
			// some time (perhaps until the window is really on screen),
			// try to set again later in event loop
			InvokeQueued(_window, [=] {
				setGeometry(geometry);
			});
		}
	}
	if constexpr (!Platform::IsMac()) {
		if (_fullscreen) {
			if (!isHidden() && !isMinimized()) {
				_window->showFullScreen();
			}
		} else if (!_windowed) {
			if (!isHidden() && !isMinimized()) {
				_window->showMaximized();
			}
		}
	}
}

void OverlayWidget::updateGeometryToScreen(bool inMove) {
	// When the last monitor is removed QGuiApplication has no screens at
	// all, so screen() is nullptr.
	const auto screen = _window->screen();
	if (!screen) {
		return;
	}
	if constexpr (Platform::IsWindows()) {
		// Qt sets screen rect in showFullScreen(), earlier one makes DWM shift content.
		if (!_window->isHidden() && !_window->isFullScreen()) {
			return;
		}
	}
	const auto available = screen->geometry();
	if (_window->geometry() == available) {
		return;
	}
	DEBUG_LOG(("Viewer Pos: Setting %1, %2, %3, %4")
		.arg(available.x())
		.arg(available.y())
		.arg(available.width())
		.arg(available.height()));
	_window->Ui::RpWidget::setGeometry(available);
}

void OverlayWidget::prepareOpenMode(const OpenRequest &request) {
	using namespace ExtrasFeatures::MediaViewer;

	initFullScreen();
	const auto wasInWindow = (_viewerHost || _embeddedHost);
	_embeddedHost = nullptr;
	_viewerHost = nullptr;
	_backdrop = QImage();
	_fullscreenForVideo = false;
	_fullScreenAnimation.stop();
	const auto article = request.embeddedHost();
	// Windows 上文章媒体与窗口内模式一样用独立窗口覆盖宿主，全屏才有展开动画。
	if (const auto host = Platform::IsWindows() ? nullptr : article) {
		_fullscreen = _windowed = false;
		_embeddedHost = std::make_unique<EmbeddedViewerHost>(
			_body,
			host,
			[=] {
				updateBodyGeometry();
				if (!isHidden()) _backdropRefreshTimer.callOnce(kBackdropRefreshDelay);
			},
			[=] { hide(); },
			[=] {
				hide();
				_embeddedHost = nullptr;
				restoreWindowMode();
			});
		_backdrop = _embeddedHost->grabBackdrop();
		return;
	}
	const auto window = (article || !inWindowEnabled())
		? nullptr
		: (request.story() || request.call())
		? nullptr
		: request.controller()
		? &request.controller()->window()
		: Core::App().activeWindow();
	const auto host = article
		? article->window()
		: window
		? window->widget().get()
		: nullptr;
	if (host && !host->isHidden() && !host->isMinimized()) {
		_viewerHost = std::make_unique<ViewerHost>(
			_window,
			host,
			[=] {
				if (!isHidden()) {
					updateGeometryToHost();
				}
			},
			// 宿主已隐藏或即将销毁，不再播放收起动画。
			[=] { hide(); });
		_backdrop = _viewerHost->grabBackdrop();
		_fullscreen = _windowed = false;
		_helper->setTitleControlsHidden(true);
		// 自绘标题栏会在屏幕顶端留一条细边，窗口内样式用不到它。
		_window->setNativeFrame(true);
		return;
	}
	if (!wasInWindow) {
		return;
	}
	restoreWindowMode();
}

void OverlayWidget::restoreWindowMode() {
	_helper->setTitleControlsHidden(false);
	_window->setNativeFrame(false);
	updateWindowMask();
	updateBodyGeometry();
	const auto mode = Core::App().settings().mediaViewPosition().maximized;
	_fullscreen = (mode == 2) || (mode == 1 && Platform::IsMac());
	_windowed = (mode == 0);
}

void OverlayWidget::updateGeometryToHost() {
	if (!_viewerHost) {
		return;
	}
	// 窗口始终铺满宿主所在屏幕，进出全屏只改内容容器和窗口区域。
	if (const auto screen = _viewerHost->screen()) {
		if (_window->screen() != screen) {
			_window->createWinId();
			window()->setScreen(screen);
		}
		const auto available = screen->geometry();
		if (_window->geometry() != available) {
			_window->Ui::RpWidget::setGeometry(available);
		}
	}
	updateBodyGeometry();
	updateWindowMask();
	const auto size = _viewerHost->geometry().size();
	if (inWindowShown()
		&& _backdrop.size() != size * _backdrop.devicePixelRatio()) {
		_backdropRefreshTimer.callOnce(kBackdropRefreshDelay);
	}
}

QRect OverlayWidget::hostRect() const {
	return _viewerHost->geometry().translated(-_window->geometry().topLeft());
}

void OverlayWidget::updateBodyGeometry() {
	if (_embeddedHost) {
		_body->setGeometry(_embeddedHost->geometry());
		updateSurfaceGeometry();
		return;
	}
	const auto outer = _wrap->widget()->rect();
	if (!_viewerHost) {
		_body->setGeometry(outer);
		return;
	}
	const auto host = hostRect().translated(-_wrap->widget()->pos());
	const auto progress = fullScreenProgress();
	const auto lerp = [&](int from, int to) {
		return anim::interpolate(from, to, progress);
	};
	_body->setGeometry(
		lerp(host.x(), outer.x()),
		lerp(host.y(), outer.y()),
		lerp(host.width(), outer.width()),
		lerp(host.height(), outer.height()));
	updateSurfaceGeometry();
	// 内容容器移动后清除原位置，避免原生合成保留上一帧的控件。
	_window->update();
	if (nativeBackdrop()) {
		updateWindowMask();
	}
}

void OverlayWidget::updateSurfaceGeometry() {
	// 固定 OpenGL 画布，避免全屏过渡每帧重建帧缓冲；外层容器负责裁剪。
	const auto size = (_viewerHost && _opengl)
		? _wrap->widget()->size()
		: _body->size();
	_widget->setGeometry(QRect(QPoint(), size));
}

void OverlayWidget::updateWindowMask() {
	// 只打开过文章媒体时，独立查看器尚未创建系统窗口。
	const auto handle = _window->windowHandle();
	if (!handle) {
		return;
	}
	if (nativeBackdrop()) {
		if (_fullscreen && !_fullScreenAnimation.animating()) {
			handle->setMask(QRegion());
			return;
		}
		// 系统模糊也随内容区域展开，避免一开始就铺满整个屏幕。
		const auto offset = _body->mapTo(_window, QPoint());
		auto shape = QPainterPath();
		const auto radius = hostCornerRadius();
		shape.addRoundedRect(roundingRect().translated(offset), radius, radius);
		handle->setMask(QRegion(shape.toFillPolygon().toPolygon())
			& QRegion(QRect(offset, _body->size())));
		return;
	}
	// 窗口内只露出宿主那块，区域外的点击落到下层窗口；展开和全屏时整窗可见。
	if (!_viewerHost || _fullscreen || _fullScreenAnimation.animating()) {
		handle->setMask(QRegion());
	} else if (_window->isFullScreen()) {
		// 全屏前窗口带系统外框，Qt 会按外框偏移区域，所以全屏后再设置；
		// 设在 QWindow 上，区域相同也会重新应用。
		handle->setMask(QRegion(hostRect()));
	}
}

void OverlayWidget::startFullScreenAnimation(float64 from) {
	const auto to = _fullscreen ? 1. : 0.;
	_viewerHost->setFullScreenBackdrop(true);
	_fullScreenAnimation.start([=] {
		updateBodyGeometry();
		if (!_fullScreenAnimation.animating()) {
			if (!_fullscreen) {
				_viewerHost->setFullScreenBackdrop(false);
			}
			updateWindowMask();
		}
	}, from, to, st::extrasViewerFullScreenDuration, anim::easeOutCubic);
	updateWindowMask();
	updateBodyGeometry();
	update();
}

void OverlayWidget::refreshBackdrop() {
	if ((!inWindowShown() && !_embeddedHost) || isHidden()) {
		return;
	}
	_backdrop = _embeddedHost
		? _embeddedHost->grabBackdrop()
		: _viewerHost->grabBackdrop();
	update();
}

bool OverlayWidget::inWindowShown() const {
	return _viewerHost && !_fullscreen;
}

bool OverlayWidget::lightboxStyle() const {
	return _viewerHost || _embeddedHost;
}

float64 OverlayWidget::fullScreenProgress() const {
	return _fullScreenAnimation.value(_fullscreen ? 1. : 0.);
}

float64 OverlayWidget::backdropOpacity() const {
	return _embeddedHost && !_backdrop.isNull() ? 1.
		: (_viewerHost && !_backdrop.isNull())
		? (1. - fullScreenProgress())
		: 0.;
}

QRect OverlayWidget::backdropRect() const {
	return _embeddedHost ? _body->rect()
		: hostRect().translated(-_body->mapTo(_window, QPoint()));
}

bool OverlayWidget::nativeBackdrop() const {
	return _viewerHost && _viewerHost->nativeBackdrop();
}

QColor OverlayWidget::backdropColor() const {
	return nativeBackdrop()
		? ExtrasFeatures::MediaViewer::backdropTint()
		: _fullScreenVideo
		? st::mediaviewVideoBg->c
		: st::mediaviewBg->c;
}

float64 OverlayWidget::hostCornerRadius() const {
	if (!_viewerHost) {
		return 0.;
	}
	return _viewerHost->cornerRadius() * (1. - fullScreenProgress());
}

QRectF OverlayWidget::roundingRect() const {
	const auto rect = QRectF(0., 0., width(), height());
	return _viewerHost
		? rect.marginsAdded(_viewerHost->cornerMargins() * (1. - fullScreenProgress()))
		: rect;
}

void OverlayWidget::updateControlsGeometry() {
	updateNavigationControlsGeometry();

	_saveMsg.moveTo(
		(width() - _saveMsg.width()) / 2,
		_minUsedTop + (_maxUsedHeight - _saveMsg.height()) / 2);
	_photoRadialRect = QRect(
		QPoint(
			(width() - st::radialSize.width()) / 2,
			_minUsedTop + (_maxUsedHeight - st::radialSize.height()) / 2),
		st::radialSize);

	const auto bottom = st::mediaviewShadowBottom.height();
	const auto top = st::mediaviewShadowTop.size();
	_bottomShadowRect = QRect(0, height() - bottom, width(), bottom);
	_topShadowRect = QRect(
		QPoint(topShadowOnTheRight() ? (width() - top.width()) : 0, 0),
		top);

	updateControls();
	if (_dropdown && !_dropdown->isHidden()) {
		moveDropdown();
	}
	updateTtlBadgePosition();
	resizeContentByScreenSize();
	update();
}

void OverlayWidget::refreshTtlBadge(TimeId destroyAt) {
	const auto media = _message ? _message->media() : nullptr;
	const auto singleView = media
		&& media->ttlSecondsSingleView()
		&& _message->isTtlCoveredMedia();
	const auto item = ((destroyAt > 0 || singleView) && _message)
		? _message->fullId()
		: FullMsgId();
	if (_ttlBadgeItem == item && _ttlBadgeDestroyAt == destroyAt) {
		return;
	}
	_ttlBadgeItem = item;
	_ttlBadgeDestroyAt = destroyAt;
	_ttlTooltip = nullptr;
	if (!item) {
		_ttlBadge = nullptr;
		return;
	}
	if (singleView) {
		_ttlBadge = Ui::MakeTtlOnceBadge(_body);
		const auto isVideo = (media->document() != nullptr);
		auto text = _message->out()
			? (isVideo
				? tr::lng_ttl_video_tooltip_out
				: tr::lng_ttl_photo_tooltip_out)(
					lt_user,
					rpl::single(
						_message->history()->peer->shortName()
					) | rpl::map(tr::rich),
					tr::rich)
			: (isVideo
				? tr::lng_ttl_video_tooltip_in
				: tr::lng_ttl_photo_tooltip_in)(tr::rich);
		_ttlTooltip = std::make_unique<Ui::ImportantTooltip>(
			_body,
			object_ptr<Ui::PaddingWrap<Ui::RpWidget>>(
				_body,
				Ui::MakeTtlTooltipContent(_body, std::move(text)),
				st::defaultImportantTooltip.padding),
			st::dialogsStoriesTooltip);
		_ttlTooltip->toggleFast(true);
	} else {
		const auto ttl = media ? media->ttlSeconds() : crl::time();
		_ttlBadge = Ui::MakeTtlCountdownBadge(_body, destroyAt, ttl);
	}
	updateTtlBadgePosition();
}

void OverlayWidget::updateTtlBadgePosition() {
	if (!_ttlBadge) {
		return;
	}
	const auto skip = st::mediaviewTtlSkip;
	const auto margin = st::ttlMediaBadgeMargin;
	const auto left = topShadowOnTheRight()
		? (skip - margin)
		: (width() - _ttlBadge->width() - skip + margin);
	const auto top = _minUsedTop
		+ (lightboxStyle() ? ExtrasFeatures::MediaViewer::topBarHeight() : 0);
	_ttlBadge->move(left, top + skip - margin);
	_ttlBadge->raise();
	if (_ttlTooltip) {
		const auto badge = QRect(
			_ttlBadge->pos() + QPoint(margin, margin),
			Size(st::ttlMediaBadgeSize));
		const auto tooltipSkip = st::mediaviewTtlTooltipSkip;
		_ttlTooltip->pointAt(badge, RectPart::Bottom, [=](QSize size) {
			return QPoint(
				std::max(
					std::min(
						rect::right(badge) - size.width(),
						width() - skip - size.width()),
					skip),
				rect::bottom(badge) + tooltipSkip);
		});
		_ttlTooltip->raise();
	}
}

void OverlayWidget::markTimedMediaRead() {
	const auto item = _message;
	if (!item || !item->isTtlCoveredMedia()) {
		return;
	} else if (item->isIncomingUnreadMedia()) {
		item->history()->session().api().markContentsRead(item);
	}
}

void OverlayWidget::checkSingleViewMediaBurn() {
	const auto item = _message;
	if (!item || item->out()) {
		return;
	}
	const auto media = item->media();
	if (media
		&& media->ttlSecondsSingleView()
		&& item->isTtlCoveredMedia()) {
		item->clearMediaAsExpired();
	}
}

void OverlayWidget::updateNavigationControlsGeometry() {
	_minUsedTop = topNotchSkip();
	_maxUsedHeight = height() - _minUsedTop;

	const auto overRect = QRect(
		QPoint(),
		QSize(st::mediaviewIconOver, st::mediaviewIconOver));
	if (lightboxStyle() && !_stories) {
		// 窗口内样式的翻页按钮是左右两侧垂直居中的圆形，只有圆形可点。
		const auto size = st::extrasViewerNavSize;
		const auto skip = st::extrasViewerNavSkip;
		const auto top = _minUsedTop + (_maxUsedHeight - size) / 2;
		_leftNav = _leftNavOver = QRect(skip, top, size, size);
		_rightNav = _rightNavOver = QRect(
			width() - skip - size,
			top,
			size,
			size);
		_leftNavIcon = style::centerrect(_leftNav, st::mediaviewLeft);
		_rightNavIcon = style::centerrect(_rightNav, st::mediaviewRight);
		return;
	}
	const auto navSize = _stories
		? st::storiesControlSize
		: st::mediaviewControlSize;
	const auto navSkip = st::mediaviewHeaderTop;
	const auto xLeft = _stories ? (_x - navSize) : 0;
	const auto xRight = _stories ? (_x + _w) : (width() - navSize);
	_leftNav = QRect(
		xLeft,
		_minUsedTop + navSkip,
		navSize,
		_maxUsedHeight - 2 * navSkip);
	_leftNavOver = _stories
		? QRect()
		: style::centerrect(_leftNav, overRect);
	_leftNavIcon = style::centerrect(
		_leftNav,
		_stories ? st::storiesLeft : st::mediaviewLeft);
	_rightNav = QRect(
		xRight,
		_minUsedTop + navSkip,
		navSize,
		_maxUsedHeight - 2 * navSkip);
	_rightNavOver = _stories
		? QRect()
		: style::centerrect(_rightNav, overRect);
	_rightNavIcon = style::centerrect(
		_rightNav,
		_stories ? st::storiesRight : st::mediaviewRight);
}

bool OverlayWidget::topShadowOnTheRight() const {
	return _topShadowRight.current();
}

QSize OverlayWidget::flipSizeByRotation(QSize size) const {
	return FlipSizeByRotation(size, _rotation);
}

bool OverlayWidget::hasCopyMediaRestriction(bool skipPremiumCheck) const {
	if (const auto story = _stories ? _stories->story() : nullptr) {
		if (story->call()) {
			return true;
		}
	}
	// AyuGram: removed; allow downloading any stories
	return false;
}

bool OverlayWidget::showCopyMediaRestriction(bool skipPRemiumCheck) {
	if (!hasCopyMediaRestriction(skipPRemiumCheck)) {
		return false;
	} else if (_stories) {
		uiShow()->showToast(tr::lng_error_nocopy_story(tr::now));
	} else if (_history) {
		uiShow()->showToast(_history->peer->isBroadcast()
			? tr::lng_error_nocopy_channel(tr::now)
			: _history->peer->isUser()
			? tr::lng_error_nocopy_user(tr::now)
			: tr::lng_error_nocopy_group(tr::now));
	}
	return true;
}

bool OverlayWidget::videoShown() const {
	return _streamed
		&& _streamed->ready
		&& !_streamed->instance.info().video.cover.isNull();
}

QSize OverlayWidget::videoSize() const {
	Expects(videoShown());

	const auto use = (_document && _chosenQuality != _document)
		? _chosenQuality->dimensions
		: _streamed->instance.info().video.size;
	return flipSizeByRotation(BoundDisplaySize(use));
}

bool OverlayWidget::streamingRequiresControls() const {
	return !_stories
		&& _document;
	// AyuGram: allow vieo messages seeking
	//  && (!_document->isAnimation() || _document->isVideoMessage());
}

QImage OverlayWidget::videoFrame() const {
	Expects(videoShown());

	auto request = Streaming::FrameRequest();
	//request.radius = (_document && _document->isVideoMessage())
	//	? ImageRoundRadius::Ellipse
	//	: ImageRoundRadius::None;
	return _streamed->instance.player().ready()
		? _streamed->instance.frame(request)
		: _streamed->instance.info().video.cover;
}

Streaming::FrameWithInfo OverlayWidget::videoFrameWithInfo() const {
	Expects(videoShown());

	return _streamed->instance.player().ready()
		? _streamed->instance.frameWithInfo()
		: Streaming::FrameWithInfo{
			.image = _streamed->instance.info().video.cover,
			.format = Streaming::FrameFormat::ARGB32,
			.index = -2,
			.alpha = _streamed->instance.info().video.alpha,
		};
}

QImage OverlayWidget::currentVideoFrameImage() const {
	return _streamed->instance.player().ready()
		? _streamed->instance.player().currentFrameImage()
		: _streamed->instance.info().video.cover;
}

int OverlayWidget::streamedIndex() const {
	return _streamedCreated;
}

bool OverlayWidget::documentContentShown() const {
	return _document && (!_staticContent.isNull() || videoShown());
}

bool OverlayWidget::documentBubbleShown() const {
	return (!_photo && !_document)
		|| (_document
			&& !_themePreviewShown
			&& !_streamed
			&& _staticContent.isNull());
}

void OverlayWidget::setStaticContent(QImage image) {
	if (image.width() > kMaxDisplayImageSize
		|| image.height() > kMaxDisplayImageSize) {
		image = image.scaled(
			BoundDisplaySize(image.size()),
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
	}
	constexpr auto kGood = QImage::Format_ARGB32_Premultiplied;
	if (!image.isNull()
		&& image.format() != kGood
		&& image.format() != QImage::Format_RGB32) {
		image = std::move(image).convertToFormat(kGood);
	}
	image.setDevicePixelRatio(style::DevicePixelRatio());
	if (_flip) {
		image = image.mirrored(_flip & Qt::Horizontal, _flip & Qt::Vertical);
	}
	_translation->invalidateImage();
	_staticContent = std::move(image);
	_staticContentTransparent = IsSemitransparent(_staticContent);
	refreshRecognitionResult();
}

bool OverlayWidget::contentShown() const {
	return _photo || documentContentShown();
}

bool OverlayWidget::opaqueContentShown() const {
	return contentShown()
		&& (!_staticContentTransparent
			|| !_document
			|| (!_document->isVideoMessage()
				&& !_document->sticker()
				&& (!_streamed || !_streamed->instance.info().video.alpha)));
}

void OverlayWidget::clearStreaming(bool savePosition) {
	cancelPendingFrameSteps();
	finishSystemMediaControls();
	if (_streamed && _document && savePosition) {
		Media::Player::SaveLastPlaybackPosition(
			_document,
			_streamed->instance.player().prepareLegacyState());
	}
	_fullScreenVideo = false;
	_streamed = nullptr;
}

void OverlayWidget::documentUpdated(not_null<DocumentData*> document) {
	if (_document != document) {
		return;
	} else if (documentBubbleShown()) {
		if (_message
			&& _message->forbidsSaving()
			&& _documentMedia->loaded(true)) {
			redisplayContent();
		} else if ((_document->loading() && _docCancel->isHidden())
			|| (!_document->loading() && !_docCancel->isHidden())) {
			updateControls();
		} else if (_document->loading()) {
			updateDocSize();
			_widget->update(_docRect);
		}
	} else if (_streamed && _streamed->controls) {
		const auto ready = _documentMedia->loaded()
			? _document->size
			: _document->loading()
			? std::clamp(_document->loadOffset(), int64(), _document->size)
			: 0;
		_streamed->controls->setLoadingProgress(ready, _document->size);
	}
	if (_stories
		&& !_documentLoadingTo.isEmpty()
		&& _document->location(true).isEmpty()) {
		showSaveMsgToast(
			base::take(_documentLoadingTo),
			tr::lng_mediaview_video_saved_to);
	}
}

void OverlayWidget::changingMsgId(FullMsgId newId, MsgId oldId) {
	if (_message && _message->fullId() == newId) {
		refreshMediaViewer();
	}
}

void OverlayWidget::updateDocSize() {
	if (!_document || !documentBubbleShown()) {
		return;
	}

	const auto size = _document->size;
	_docSize = _document->loading()
		? Ui::FormatProgressText(_document->loadOffset(), size)
		: Ui::FormatSizeText(size);
	_docSizeWidth = st::mediaviewFont->width(_docSize);
	int32 maxw = st::mediaviewFileSize.width() - st::mediaviewFileIconSize - st::mediaviewFilePadding * 3;
	if (_docSizeWidth > maxw) {
		_docSize = st::mediaviewFont->elided(_docSize, maxw);
		_docSizeWidth = st::mediaviewFont->width(_docSize);
	}
}

void OverlayWidget::refreshNavVisibility() {
	if (_stories) {
		_leftNavVisible = _stories->subjumpAvailable(-1);
		_rightNavVisible = _stories->subjumpAvailable(1);
	} else if (_instantViewMediaData) {
		_leftNavVisible = _index && (*_index > 0);
		_rightNavVisible = _index
			&& (*_index + 1 < _instantViewMediaData->size());
	} else if (_sharedMediaData) {
		_leftNavVisible = _index && (*_index > 0);
		_rightNavVisible = _index && (*_index + 1 < _sharedMediaData->size());
	} else if (_userPhotosData) {
		_leftNavVisible = _index && (*_index > 0);
		_rightNavVisible = _index && (*_index + 1 < _userPhotosData->size());
	} else if (_collageData) {
		_leftNavVisible = _index && (*_index > 0);
		_rightNavVisible = _index && (*_index + 1 < _collageData->items.size());
	} else {
		_leftNavVisible = false;
		_rightNavVisible = false;
	}
}

bool OverlayWidget::computeSaveButtonVisible() const {
	if (hasCopyMediaRestriction(true)) {
		return false;
	} else if (_photo) {
		return _photo->hasVideo() || _photoMedia->loaded();
	} else if (_document) {
		return _document->filepath(true).isEmpty() && !_document->loading();
	} else {
		return false;
	}
}

void OverlayWidget::checkForSaveLoaded() {
	if (_savePhotoVideoWhenLoaded == SavePhotoVideo::None) {
		return;
	} else if (!_photo
		|| !_photo->hasVideo()
		|| _photoMedia->videoContent(Data::PhotoSize::Large).isEmpty()) {
		return;
	} else if (_savePhotoVideoWhenLoaded == SavePhotoVideo::QuickSave) {
		_savePhotoVideoWhenLoaded = SavePhotoVideo::None;
		downloadMedia();
	} else if (_savePhotoVideoWhenLoaded == SavePhotoVideo::SaveAs) {
		_savePhotoVideoWhenLoaded = SavePhotoVideo::None;
		saveAs();
	} else {
		Unexpected("SavePhotoVideo in OverlayWidget::checkForSaveLoaded.");
	}
}

void OverlayWidget::showPremiumDownloadPromo() {
	const auto filter = [=](const auto &...) {
		if (const auto window = uiShow()->resolveWindow()) {
			ShowPremiumPreviewBox(window, PremiumFeature::Stories);
			window->window().activate();
		}
		return false;
	};
	uiShow()->showToast({
		.text = tr::lng_stories_save_promo(
			tr::now,
			lt_link,
			tr::link(
				tr::bold(
					tr::lng_send_as_premium_required_link(tr::now))),
			tr::marked),
		.filter = filter,
		.adaptive = true,
		.duration = kStorySavePromoDuration,
	});
}

bool OverlayWidget::stateAnimationCallback(crl::time now) {
	if (anim::Disabled()) {
		now += st::mediaviewShowDuration + st::mediaviewHideDuration;
	}
	for (auto i = begin(_animations); i != end(_animations);) {
		const auto &[state, started] = *i;
		updateOverRect(state);
		const auto dt = float64(now - started) / st::mediaviewFadeDuration;
		if (dt >= 1) {
			_animationOpacities.erase(state);
			i = _animations.erase(i);
		} else {
			_animationOpacities[state].update(dt, anim::linear);
			++i;
		}
	}
	return !_animations.empty() || updateControlsAnimation(now);
}

bool OverlayWidget::updateControlsAnimation(crl::time now) {
	if (_controlsState != ControlsShowing
		&& _controlsState != ControlsHiding) {
		return false;
	}
	const auto duration = (_controlsState == ControlsShowing)
		? st::mediaviewShowDuration
		: st::mediaviewHideDuration;
	const auto dt = float64(now - _controlsAnimStarted)
		/ duration;
	if (dt >= 1) {
		_controlsOpacity.finish();
		_controlsState = (_controlsState == ControlsShowing)
			? ControlsShown
			: ControlsHidden;
		updateCursor();
	} else {
		_controlsOpacity.update(dt, anim::linear);
	}
	if (_sponsoredButton) {
		const auto value = _controlsOpacity.current();
		_sponsoredButton->setOpacity(value);
		_sponsoredButton->setAttribute(
			Qt::WA_TransparentForMouseEvents,
			value < 1);
	}
	if (_voteButton) {
		const auto value = _controlsOpacity.current();
		if (const auto e = _voteButton->graphicsEffect()) {
			static_cast<QGraphicsOpacityEffect*>(e)->setOpacity(value);
		}
		_voteButton->setAttribute(
			Qt::WA_TransparentForMouseEvents,
			value < 1);
	}
	if (_pollVotersWidget) {
		const auto value = _controlsOpacity.current();
		if (const auto e = _pollVotersWidget->graphicsEffect()) {
			static_cast<QGraphicsOpacityEffect*>(e)->setOpacity(value);
		}
		_pollVotersWidget->setAttribute(
			Qt::WA_TransparentForMouseEvents,
			value < 1);
	}
	_helper->setControlsOpacity(_controlsOpacity.current());
	const auto content = finalContentRect();
	const auto siblingType = (_over == Over::LeftStories)
		? Stories::SiblingType::Left
		: Stories::SiblingType::Right;
	const auto toUpdate = QRegion()
		+ (_over == Over::Left ? _leftNavOver : _leftNavIcon)
		+ (_over == Over::Right ? _rightNavOver : _rightNavIcon)
		+ (_over == Over::Save ? _saveNavOver : _saveNavIcon)
		+ (_over == Over::Share ? _shareNavOver : _shareNavIcon)
		+ (_over == Over::Rotate ? _rotateNavOver : _rotateNavIcon)
		+ (_over == Over::More ? _moreNavOver : _moreNavIcon)
		+ (_over == Over::Draw ? _drawNavOver : _drawNavIcon)
		+ (_over == Over::Recognize
			? _recognizeNavOver
			: _recognizeNavIcon)
		+ ((_stories
			&& (_over == Over::LeftStories || _over == Over::RightStories))
			? _stories->sibling(siblingType).layout.geometry
			: QRect())
		+ _headerNav
		+ _nameNav
		+ _separatorNav
		+ _dateNav
		+ _captionRect.marginsAdded(st::mediaviewCaptionPadding)
		+ _groupThumbsRect
		+ content.intersected(_bottomShadowRect)
		+ content.intersected(_topShadowRect);
	update(toUpdate);
	return (dt < 1);
}

void OverlayWidget::waitingAnimationCallback() {
	if (!anim::Disabled()) {
		update(radialRect());
	}
}

void OverlayWidget::updateCursor() {
	setCursor((_clickHandlerActive || _clickHandlerPressed)
		? style::cur_pointer
		: (_controlsState == ControlsHidden)
		? Qt::BlankCursor
		: (_over == Over::None || (_over == Over::Video && _stories))
		? style::cur_default
		: style::cur_pointer);
}

int OverlayWidget::finalContentRotation() const {
	return _streamed
		? ((_rotation + (_streamed
			? _streamed->instance.info().video.rotation
			: 0)) % 360)
		: _rotation;
}

QRect OverlayWidget::finalContentRect() const {
	return QRect(_x, _y, _w, _h).translated(dragOvershoot());
}

OverlayWidget::ContentGeometry OverlayWidget::contentGeometry() const {
	if (_stories) {
		auto result = storiesContentGeometry(_stories->contentLayout());
		if (!_caption.isEmpty()) {
			const auto hidden = _storyCaptionLayer->isHidden();
			const auto shadow = storyCaptionShadow();
			result.bottomShadowSkip = hidden
				? height() - rect::bottom(shadow)
				: -st::storiesShadowBottom.height();
		}
		return result;
	}
	const auto controlsOpacity = _controlsOpacity.current();
	const auto toRotation = qreal(finalContentRotation());
	const auto toRectRotated = QRectF(finalContentRect());
	const auto toRectCenter = rect::center(toRectRotated);
	const auto toRect = ((int(toRotation) % 180) == 90)
		? QRectF(
			toRectCenter.x() - toRectRotated.height() / 2.,
			toRectCenter.y() - toRectRotated.width() / 2.,
			toRectRotated.height(),
			toRectRotated.width())
		: toRectRotated;
	if (!_geometryAnimation.animating()) {
		return withShowAnimation({ toRect, toRotation, controlsOpacity });
	}
	const auto fromRect = _oldGeometry.rect;
	const auto fromRotation = _oldGeometry.rotation;
	const auto progress = _geometryAnimation.value(1.);
	const auto rotationDelta = (toRotation - fromRotation);
	const auto useRotationDelta = (rotationDelta > 180.)
		? (rotationDelta - 360.)
		: (rotationDelta <= -180.)
		? (rotationDelta + 360.)
		: rotationDelta;
	const auto rotation = fromRotation + useRotationDelta * progress;
	const auto useRotation = (rotation > 360.)
		? (rotation - 360.)
		: (rotation < 0.)
		? (rotation + 360.)
		: rotation;
	const auto useRect = QRectF(
		fromRect.x() + (toRect.x() - fromRect.x()) * progress,
		fromRect.y() + (toRect.y() - fromRect.y()) * progress,
		fromRect.width() + (toRect.width() - fromRect.width()) * progress,
		fromRect.height() + (toRect.height() - fromRect.height()) * progress
	);
	return withShowAnimation({ useRect, useRotation, controlsOpacity });
}

auto OverlayWidget::withShowAnimation(ContentGeometry geometry) const
-> ContentGeometry {
	if (!_showAnimationPending && !_showAnimation.animating()) {
		return geometry;
	}
	const auto progress = shownProgress();
	const auto rect = geometry.rect;
	const auto size = rect.size()
		* (kShowScale + (1. - kShowScale) * progress);
	geometry.rect = QRectF(
		rect.center() - QPointF(size.width(), size.height()) / 2.,
		size);
	geometry.controlsOpacity *= progress;
	geometry.opacity = progress;
	return geometry;
}

OverlayWidget::ContentGeometry OverlayWidget::storiesContentGeometry(
		const Stories::ContentLayout &layout,
		float64 scale) const {
	return {
		.rect = QRectF(layout.geometry),
		.controlsOpacity = kStoriesControlsOpacity,
		.fade = layout.fade,
		.scale = scale,
		.roundRadius = layout.radius,
		.topShadowShown = !layout.headerOutside,
	};
}

void OverlayWidget::updateContentRect() {
	if (_opengl) {
		update();
	} else {
		update(finalContentRect());
	}
}

void OverlayWidget::contentSizeChanged() {
	_width = _w;
	_height = _h;
	resizeContentByScreenSize();
}

void OverlayWidget::recountSkipTop() {
	const auto controllerBottomNoFullScreenVideo = _groupThumbs
		? _groupThumbsTop
		: height();
	// We need the bottom in case of non-full-screen-video mode
	// to count correct _availableHeight in non-full-screen-video mode.
	//
	// Originally this is controls->y() - padding.bottom().
	const auto bottom = (_streamed
		&& _streamed->controls
		&& !controllerOverContent())
		? (controllerBottomNoFullScreenVideo
			- _streamed->controls->height()
			- 2 * st::mediaviewCaptionPadding.bottom())
		: height();
	const auto skipHeightBottom = (height() - bottom);
	if (lightboxStyle() && !_fullScreenVideo) {
		// 四周固定留白，底部留白已容纳缩略图条。
		const auto &padding = st::extrasViewerContentPadding;
		_skipTop = _minUsedTop + padding.top();
		_availableHeight = height()
			- _skipTop
			- std::max(padding.bottom(), skipHeightBottom);
		return;
	}
	_skipTop = _minUsedTop + std::min(
		std::max(
			st::mediaviewCaptionMargin.height(),
			height() - _height - skipHeightBottom),
		skipHeightBottom);
	_availableHeight = height() - skipHeightBottom - _skipTop;
	if (_fullScreenVideo && skipHeightBottom > 0 && _width > 0) {
		const auto h = width() * _height / _width;
		const auto topAllFit = _maxUsedHeight - skipHeightBottom - h;
		if (_skipTop > topAllFit) {
			_skipTop = std::max(topAllFit, 0);
		}
	}
}

void OverlayWidget::resizeContentByScreenSize() {
	if (_stories) {
		const auto content = _stories->finalShownGeometry();
		_x = content.x();
		_y = content.y();
		_w = content.width();
		_h = content.height();
		_zoom = 0;
		updateNavigationControlsGeometry();
		if (_videoStream) {
			_videoStream->updateGeometry(_x, _y, _w, _h);
		}
		return;
	} else if (_videoStream) {
		_w = _body->width() / 2;
		_h = _body->height() / 2;
		_x = (_body->width() - _w) / 2;
		_y = (_body->height() - _h) / 2;
		_videoStream->updateGeometry(_x, _y, _w, _h);
		return;
	}
	recountSkipTop();
	clearDragOvershoot();
	const auto availableWidth = (lightboxStyle() && !_fullScreenVideo)
		? (width() - 2 * lightboxSidePadding())
		: width();
	const auto countZoomFor = [&](int outerw, int outerh) {
		auto result = float64(outerw) / _width;
		if (_height * result > outerh) {
			result = float64(outerh) / _height;
		}
		if (result >= 1.) {
			result -= 1.;
		} else {
			result = 1. - (1. / result);
		}
		return result;
	};
	if (_width > 0 && _height > 0) {
		_zoomToDefault = countZoomFor(availableWidth, _availableHeight);
		_zoomToScreen = countZoomFor(width(), _maxUsedHeight);
	} else {
		_zoomToDefault = _zoomToScreen = 0;
	}
	const auto usew = _fullScreenVideo ? width() : availableWidth;
	const auto useh = _fullScreenVideo ? _maxUsedHeight : _availableHeight;
	if ((_width > usew) || (_height > useh) || _fullScreenVideo) {
		const auto use = _fullScreenVideo ? _zoomToScreen : _zoomToDefault;
		_zoom = kZoomToScreenLevel;
		if (use >= 0) {
			_w = int(base::SafeRound(_width * (use + 1)));
			_h = int(base::SafeRound(_height * (use + 1)));
		} else {
			_w = int(base::SafeRound(_width / (-use + 1)));
			_h = int(base::SafeRound(_height / (-use + 1)));
		}
	} else {
		_zoom = 0;
		_w = _width;
		_h = _height;
	}
	_x = (width() - _w) / 2;
	_y = _fullScreenVideo
		? (_minUsedTop + (_maxUsedHeight - _h) / 2)
		: (_skipTop + (useh - _h) / 2);
	_geometryAnimation.stop();
}

float64 OverlayWidget::radialProgress() const {
	if (_document) {
		return _documentMedia->progress();
	} else if (_photo) {
		return _photoMedia->progress();
	}
	return 1.;
}

void OverlayWidget::clearSession() {
	if (!isHidden()) {
		hide();
	}
	_sessionLifetime.destroy();
	ExtrasFeatures::StreamerMode::bindWidgetWindow(_window, 0, lifetime());
	if (!_animations.empty()) {
		_animations.clear();
		_stateAnimation.stop();
	}
	if (!_animationOpacities.empty()) {
		_animationOpacities.clear();
	}
	clearStreaming();
	_gallery = nullptr;
	_openFileOrigin = {};
	setContext(v::null);
	_from = nullptr;
	_fromName = QString();
	assignMediaPointer(nullptr);
	_viewingVideoCovers = false;
	_fullScreenVideo = false;
	_caption.clear();
	_sharedMedia = nullptr;
	_userPhotos = nullptr;
	_instantViewMedia = nullptr;
	_instantViewMediaData = std::nullopt;
	_collage = nullptr;
	_translation->clear();
	_session = nullptr;
}

OverlayWidget::~OverlayWidget() {
	if (_dropdown) {
		_dropdown->lifetime().destroy();
		_dropdown = nullptr;
	}
	clearSession();
}

void OverlayWidget::assignMediaPointer(DocumentData *document) {
	_videoCoverDocument = nullptr;
	_savePhotoVideoWhenLoaded = SavePhotoVideo::None;
	_flip = {};
	_photo = nullptr;
	_photoMedia = nullptr;
	_videoStream = nullptr;
	const auto documentChanged = (_document != document);
	if (documentChanged) {
		_streamedQualityChangeFrame = QImage();
		_streamedQualityChangeFinished = false;
		if ((_document = document)) {
			_quality = _document->initialPlaybackVideoQuality(
				Core::App().settings().videoQuality());
			_chosenQuality = _document->chooseQuality(_message, _quality);
			_documentMedia = _document->createMediaView();
		} else {
			_chosenQuality = nullptr;
			_documentMedia = nullptr;
		}
		_documentLoadingTo = QString();
	}
	const auto videoCover = _document
		? LookupVideoCover(_document, _message)
		: nullptr;
	if (!documentChanged && _videoCover == videoCover) {
		return;
	}
	_videoCover = videoCover;
	if (_videoCover) {
		_videoCoverMedia = _videoCover->createMediaView();
		_videoCoverMedia->wanted(Data::PhotoSize::Large, fileOrigin());
	} else {
		_videoCoverMedia = nullptr;
		if (_document) {
			_documentMedia->goodThumbnailWanted();
			_documentMedia->thumbnailWanted(fileOrigin());
		}
	}
}

void OverlayWidget::assignMediaPointer(not_null<PhotoData*> photo) {
	_savePhotoVideoWhenLoaded = SavePhotoVideo::None;
	_chosenQuality = nullptr;
	_streamedQualityChangeFrame = QImage();
	_streamedQualityChangeFinished = false;
	_document = nullptr;
	_documentMedia = nullptr;
	_documentLoadingTo = QString();
	_videoCover = nullptr;
	_videoCoverMedia = nullptr;
	_videoStream = nullptr;
	if (_photo != photo) {
		_flip = {};
		_photo = photo;
		_photoMedia = _photo->createMediaView();
		_photoMedia->wanted(Data::PhotoSize::Small, fileOrigin());
		if (!_photo->hasVideo() || _photo->videoPlaybackFailed()) {
			_photo->load(fileOrigin(), LoadFromCloudOrLocal, true);
		}
	}
}

void OverlayWidget::assignMediaPointer(
		std::shared_ptr<Data::GroupCall> call) {
	_savePhotoVideoWhenLoaded = SavePhotoVideo::None;
	_chosenQuality = nullptr;
	_streamedQualityChangeFrame = QImage();
	_streamedQualityChangeFinished = false;
	_document = nullptr;
	_documentMedia = nullptr;
	_documentLoadingTo = QString();
	_videoCover = nullptr;
	_videoCoverMedia = nullptr;
	_flip = {};
	_photo = nullptr;
	_photoMedia = nullptr;

	_videoStream = nullptr;
	_videoStream = std::make_unique<VideoStream>(
		_body,
		_surface.get(),
		_opengl,
		_wrap->backend(),
		uiShow(),
		std::move(call),
		_callLinkSlug,
		_callJoinMessageId);
	_videoStream->closeRequests() | rpl::on_next([=] {
		close();
	}, _videoStream->lifetime());
	if (const auto stories = _stories.get()) {
		stories->updateVideoStream(_videoStream->call());
		_videoStream->toggleCommentsOn(stories->commentsShownValue());
	}
	_widget->lower();
}

void OverlayWidget::clickHandlerActiveChanged(
		const ClickHandlerPtr &p,
		bool active) {
	_clickHandlerActive = active;
	updateCursor();
	update(QRegion(_saveMsg) + captionGeometry());
}

void OverlayWidget::clickHandlerPressedChanged(
		const ClickHandlerPtr &p,
		bool pressed) {
	_clickHandlerPressed = pressed;
	updateCursor();
	update(QRegion(_saveMsg) + captionGeometry());
}

rpl::lifetime &OverlayWidget::lifetime() {
	return _surface->lifetime();
}

void OverlayWidget::showSaveMsgFile() {
	File::ShowInFolder(_saveMsgFilename);
}

void OverlayWidget::close() {
	if (isHidden() || startHideAnimation()) {
		return;
	}
	hide();
	_helper->clearState();
}

float64 OverlayWidget::shownProgress() const {
	return _showAnimationPending
		? 0.
		: _showAnimation.value(_hidingAnimated ? 0. : 1.);
}

void OverlayWidget::prepareShowAnimation() {
	_showAnimationPending = true;
	_hidingAnimated = false;
	_widget->setAttribute(Qt::WA_TransparentForMouseEvents, false);
	if (_streamed && _streamed->controls) {
		_streamed->controls->hideInstantly();
	}
}

void OverlayWidget::startShowAnimation() {
	_showAnimationPending = false;
	_showAnimation.start(
		[=] { showAnimationCallback(); },
		0.,
		1.,
		st::extrasViewerShowDuration,
		anim::easeOutCubic);
}

bool OverlayWidget::startHideAnimation() {
	if (_hidingAnimated) {
		return true;
	} else if (!_viewerHost
		|| _stories
		|| _fullscreen
		|| _fullScreenAnimation.animating()) {
		return false;
	}
	_hidingAnimated = true;
	// 收起过程中不再响应点击，避免误触到正在消失的控件。
	_widget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
	if (_menu) {
		_menu->hideMenu(true);
	}
	if (_streamed && _streamed->controls) {
		_streamed->controls->hideInstantly();
	}
	_showAnimation.start(
		[=] { showAnimationCallback(); },
		_showAnimation.value(1.),
		0.,
		st::extrasViewerHideDuration,
		anim::easeOutCubic);
	return true;
}

void OverlayWidget::showAnimationCallback() {
	update();
	if (!_hidingAnimated
		&& shownProgress() >= kShowControlsFrom
		&& _streamed
		&& _streamed->controls) {
		// 视频控制条和顶栏等控件一起，在展开后段才淡入。
		_streamed->controls->showAnimated();
	}
	if (!_showAnimation.animating() && _hidingAnimated) {
		finishHideAnimation();
	}
}

void OverlayWidget::finishHideAnimation() {
	_hidingAnimated = false;
	_widget->setAttribute(Qt::WA_TransparentForMouseEvents, false);
	if (isHidden()) {
		return;
	}
	hide();
	_helper->clearState();
}

void OverlayWidget::minimize() {
	if (isHidden()) {
		return;
	}
	if (_embeddedHost) {
		_embeddedHost->minimizeHost();
		return;
	}
	_helper->minimize(_window);
}

void OverlayWidget::toggleFullScreen() {
	toggleFullScreen(!_fullscreen);
}

void OverlayWidget::toggleFullScreen(bool fullscreen) {
	if (_embeddedHost) {
		return;
	}
	_helper->clearState();
	const auto progress = fullScreenProgress();
	_fullscreen = fullscreen;
	_windowed = !fullscreen && !_viewerHost;
	if (!fullscreen) {
		_fullscreenForVideo = false;
	}
	initNormalGeometry();
	if (_viewerHost) {
		// 窗口始终全屏，只在窗口里把画面从宿主区域展开或收回。
		startFullScreenAnimation(progress);
	} else if constexpr (Platform::IsMac()) {
		_helper->beforeShow(_fullscreen);
		updateGeometry();
		_helper->afterShow(_fullscreen);
	} else if (_fullscreen) {
		_restoreFromSystemNormal = false;
		updateGeometry();
		_window->showFullScreen();
	} else {
		_wasWindowedMode = false;
		_window->showNormal();
		if (base::take(_restoreFromSystemNormal)) {
			// Native maximize restored pre-drag rect, keep it over drag-end one.
			_normalGeometry = _window->body()->mapToGlobal(
				_window->body()->rect());
		}
		updateGeometry();
		_wasWindowedMode = true;
	}
	savePosition();
	_helper->clearState();
}

void OverlayWidget::activateControls() {
	if (!_menu && !_mousePressed && !_touchMove && !_stories) {
		_controlsHideTimer.callOnce(st::mediaviewWaitHide);
	}
	if (controllerAutoHides() && !_showAnimation.animating()) {
		if (_streamed && _streamed->controls) {
			_streamed->controls->showAnimated();
		}
	}
	if (_controlsState == ControlsHiding || _controlsState == ControlsHidden) {
		_controlsState = ControlsShowing;
		_controlsAnimStarted = crl::now();
		_controlsOpacity.start(1);
		if (!_stateAnimation.animating()) {
			_stateAnimation.start();
		}
	}
}

void OverlayWidget::hideControls(bool force) {
	if (_stories) {
		_controlsState = ControlsShown;
		_controlsOpacity = anim::value(1);
		_helper->setControlsOpacity(1.);
		return;
	} else if (!force) {
		if ((_dropdown && !_dropdown->isHidden())
			|| (_streamed
				&& _streamed->controls
				&& _streamed->controls->hasMenu())
			|| _menu
			|| _mousePressed
			|| _touchMove
			|| pointerOverController()
			|| !overTooltip(_over).isEmpty()) {
			return;
		}
	}
	if (controllerAutoHides() && _streamed && _streamed->controls) {
		_streamed->controls->hideAnimated();
	}
	if (_controlsState == ControlsHiding || _controlsState == ControlsHidden) return;

	_lastMouseMovePos = _widget->mapFromGlobal(QCursor::pos());
	_controlsState = ControlsHiding;
	_controlsAnimStarted = crl::now();
	_controlsOpacity.start(0);
	if (!_stateAnimation.animating()) {
		_stateAnimation.start();
	}
}

void OverlayWidget::dropdownHidden() {
	setFocus();
	if (_stories) {
		_stories->menuShown(false);
	}
	_lastMouseMovePos = _widget->mapFromGlobal(QCursor::pos());
	updateOver(_lastMouseMovePos);
	if (!_controlsHideTimer.isActive()) {
		hideControls(true);
	}
}

void OverlayWidget::handleScreenChanged(not_null<QScreen*> screen) {
	subscribeToScreenGeometry();
	if (isHidden()) {
		return;
	}

	const auto screenList = QGuiApplication::screens();
	DEBUG_LOG(("Viewer Pos: Screen changed to: %1")
		.arg(screenList.indexOf(screen)));

	moveToScreen();
}

void OverlayWidget::subscribeToScreenGeometry() {
	_screenGeometryLifetime.destroy();
	const auto screen = _window->screen();
	if (!screen) {
		return;
	}
	base::qt_signal_producer(
		screen,
		&QScreen::geometryChanged
	) | rpl::filter([=] {
		return !isHidden() && !isMinimized() && (_fullscreen || _viewerHost);
	}) | rpl::on_next([=] {
		updateGeometry();
	}, _screenGeometryLifetime);
}

void OverlayWidget::toMessage() {
	if (!_message) {
		return;
	}
	const auto weakSession = base::make_weak(&_message->history()->session());
	const auto itemId = _message->fullId();

	// close() may drain queued work that destroys the shown message.
	close();
	if (const auto window = findWindow()) {
		if (const auto strong = weakSession.get()) {
			if (const auto item = strong->data().message(itemId)) {
				window->showMessage(item);
			}
		}
	}
}

void OverlayWidget::notifyFileDialogShown(bool shown) {
	_helper->notifyFileDialogShown(shown);
}

void OverlayWidget::saveAs() {
	if (showCopyMediaRestriction(true)) {
		return;
	} else if (hasCopyMediaRestriction()) {
		Assert(_stories != nullptr);
		showPremiumDownloadPromo();
		return;
	}
	QString file;
	if (_document) {
		const auto &location = _document->location(true);
		const auto bytes = _documentMedia->bytes();
		if (!bytes.isEmpty() || location.accessEnable()) {
			QFileInfo alreadyInfo(location.name());
			QDir alreadyDir(alreadyInfo.dir());
			QString name = alreadyInfo.fileName(), filter;
			const auto mimeType = Core::MimeTypeForName(_document->mimeString());
			QStringList p = mimeType.globPatterns();
			QString pattern = p.isEmpty() ? QString() : p.front();
			if (name.isEmpty()) {
				name = pattern.isEmpty() ? u".unknown"_q : pattern.replace('*', QString());
			}

			if (pattern.isEmpty()) {
				filter = QString();
			} else {
				filter = mimeType.filterString() + u";;"_q + FileDialog::AllFilesFilter();
			}

			file = FileNameForSave(
				_session,
				tr::lng_save_file(tr::now),
				filter,
				u"doc"_q,
				name,
				true,
				alreadyDir);
			if (!file.isEmpty() && file != location.name()) {
				auto saved = false;
				if (bytes.isEmpty()) {
					QFile(file).remove();
					saved = QFile(location.name()).copy(file);
				} else {
					auto output = QFile(file);
					if (output.open(QIODevice::WriteOnly)
						&& output.write(bytes) == bytes.size()
						&& output.flush()) {
						output.close();
						saved = true;
					}
				}
				if (saved) {
					Platform::File::PostprocessDownloaded(
						QFileInfo(file).absoluteFilePath());
				}
				if (saved && _message) {
					auto &manager = Core::App().downloadManager();
					manager.addLoaded({
						.item = _message,
						.document = _document,
					}, file, manager.computeNextStartDate());
				}
			}

			if (bytes.isEmpty()) {
				location.accessDisable();
			}
		} else {
			DocumentSaveClickHandler::SaveAndTrack(
				_message ? _message->fullId() : FullMsgId(),
				_document,
				DocumentSaveClickHandler::Mode::ToNewFile);
			updateControls();
			updateOver(_lastMouseMovePos);
		}
	} else if (_photo && _photo->hasVideo()) {
		constexpr auto large = Data::PhotoSize::Large;
		if (const auto bytes = _photoMedia->videoContent(large); !bytes.isEmpty()) {
			const auto photo = _photo;
			auto filter = u"Video Files (*.mp4);;"_q + FileDialog::AllFilesFilter();
			FileDialog::GetWritePath(
				_body->window(),
				tr::lng_save_video(tr::now),
				filter,
				filedialogDefaultName(
					u"photo"_q,
					u".mp4"_q,
					QString(),
					false,
					_photo->date()),
				crl::guard(_window, [=](const QString &result) {
					QFile f(result);
					if (!result.isEmpty()
						&& _photo == photo
						&& f.open(QIODevice::WriteOnly)
						&& f.write(bytes) == bytes.size()
						&& f.flush()) {
						f.close();
						Platform::File::PostprocessDownloaded(
							QFileInfo(f).absoluteFilePath());
					}
				}));
		} else {
			_photo->loadVideo(large, fileOrigin());
			_savePhotoVideoWhenLoaded = SavePhotoVideo::SaveAs;
		}
	} else {
		if (!_photo || !_photoMedia->loaded()) {
			return;
		}

		const auto media = _photoMedia;
		const auto photo = _photo;
		const auto filter = u"JPEG Image (*.jpg);;"_q
			+ FileDialog::AllFilesFilter();
		FileDialog::GetWritePath(
			_body->window(),
			tr::lng_save_photo(tr::now),
			filter,
			filedialogDefaultName(
				u"photo"_q,
				u".jpg"_q,
				QString(),
				false,
				_photo->date()),
			crl::guard(_window, [=](const QString &result) {
				if (!result.isEmpty() && _photo == photo) {
					media->saveToFile(result);
				}
			}));
	}
	activate();
}

void OverlayWidget::handleDocumentClick() {
	if (_document->loading()) {
		saveCancel();
	} else {
		_reShow = true;
		Data::ResolveDocument(
			findWindow(),
			_document,
			_message,
			_topicRootId,
			_monoforumPeerId,
			_drawButtonEnabled);
		if (_document && _document->loading() && !_radial.animating()) {
			_radial.start(_documentMedia->progress());
		}
		_reShow = false;
	}
}

bool OverlayWidget::canShareAtTime() const {
	const auto media = _message ? _message->media() : nullptr;
	return _document
		&& media
		&& _streamed
		&& (_document == media->document())
		&& _document->isVideoFile()
		&& !media->webpage();
}

TimeId OverlayWidget::shareAtVideoTimestamp() const {
	return _streamedPosition / crl::time(1000);
}

void OverlayWidget::shareAtTime() {
	if (!canShareAtTime()) {
		return;
	}
	if (!_streamed->instance.player().paused()
		&& !_streamed->instance.player().finished()) {
		playbackPauseResume();
	}
	const auto show = uiShow();
	const auto timestamp = shareAtVideoTimestamp();
	show->show(Stories::PrepareShareAtTimeBox(show, _message, timestamp));
}

void OverlayWidget::downloadMedia() {
	if (!_photo && !_document) {
		return;
	} else if (Core::App().settings().askDownloadPath()) {
		return saveAs();
	} else if (hasCopyMediaRestriction()) {
		if (_stories && !hasCopyMediaRestriction(true)) {
			showPremiumDownloadPromo();
		}
		return;
	}

	QString path;
	const auto session = _photo ? &_photo->session() : &_document->session();
	if (Core::App().settings().downloadPath().isEmpty()) {
		path = File::DefaultDownloadPath(session);
	} else if (Core::App().settings().downloadPath() == FileDialog::Tmp()) {
		path = session->local().tempDirectory();
	} else {
		path = Core::App().settings().downloadPath();
	}
	if (path.isEmpty()) return;
	QString toName;
	if (_document) {
		const auto &location = _document->location(true);
		if (location.accessEnable()) {
			if (!QDir().exists(path)) QDir().mkpath(path);
			toName = filedialogNextFilename(
				base::FileNameFromUserString(_document->filename()),
				location.name(),
				path);
			if (!toName.isEmpty() && toName != location.name()) {
				QFile(toName).remove();
				if (!QFile(location.name()).copy(toName)) {
					toName = QString();
				} else if (_message) {
					auto &manager = Core::App().downloadManager();
					manager.addLoaded({
						.item = _message,
						.document = _document,
					}, toName, manager.computeNextStartDate());
				}
			}
			if (_stories && !toName.isEmpty()) {
				showSaveMsgToast(toName, tr::lng_mediaview_video_saved_to);
			}
			location.accessDisable();
		} else {
			if (_document->filepath(true).isEmpty()
				&& !_document->loading()) {
				const auto document = _document;
				const auto checkSaveStarted = [=] {
					if (isHidden() || _document != document) {
						return;
					}
					_documentLoadingTo = _document->loadingFilePath();
					if (_stories && _documentLoadingTo.isEmpty()) {
						const auto toName = _document->filepath(true);
						if (!toName.isEmpty()) {
							showSaveMsgToast(
								toName,
								tr::lng_mediaview_video_saved_to);
						}
					}
				};
				DocumentSaveClickHandler::SaveAndTrack(
					_message ? _message->fullId() : FullMsgId(),
					_document,
					DocumentSaveClickHandler::Mode::ToFile,
					crl::guard(_widget, checkSaveStarted));
			} else {
				_saveVisible = computeSaveButtonVisible();
				update(_saveNavOver);
			}
			updateOver(_lastMouseMovePos);
		}
	} else if (_photo && _photo->hasVideo()) {
		if (!_photoMedia->videoContent(Data::PhotoSize::Large).isEmpty()) {
			if (!QDir().exists(path)) {
				QDir().mkpath(path);
			}
			toName = filedialogDefaultName(u"photo"_q, u".mp4"_q, path);
			if (!_photoMedia->saveToFile(toName)) {
				toName = QString();
			}
		} else {
			_photo->loadVideo(Data::PhotoSize::Large, fileOrigin());
			_savePhotoVideoWhenLoaded = SavePhotoVideo::QuickSave;
		}
	} else {
		if (!_photo || !_photoMedia->loaded()) {
			_saveVisible = computeSaveButtonVisible();
			update(_saveNavOver);
		} else {
			if (!QDir().exists(path)) {
				QDir().mkpath(path);
			}
			toName = filedialogDefaultName(u"photo"_q, u".jpg"_q, path);
			const auto saved = _photoMedia->saveToFile(toName);
			if (!saved) {
				toName = QString();
			}
		}
	}
	if (!toName.isEmpty()) {
		showSaveMsgToast(toName, (_stories && _document)
			? tr::lng_mediaview_video_saved_to
			: tr::lng_mediaview_saved_to);
	}
}

void OverlayWidget::saveCancel() {
	if (_document && _document->loading()) {
		_document->cancel();
		if (_documentMedia->canBePlayed()) {
			redisplayContent();
		}
	}
}

void OverlayWidget::showInFolder() {
	if (!_document) return;

	auto filepath = _document->filepath(true);
	if (!filepath.isEmpty()) {
		File::ShowInFolder(filepath);
		if (!_windowed) {
			close();
		}
	}
}

void OverlayWidget::forwardMedia() {
	if (!_session) {
		return;
	}
	const auto &active = _session->windows();
	if (active.empty()) {
		return;
	}
	const auto id = (_message && _message->allowsForward())
		? _message->fullId()
		: FullMsgId();
	if (id) {
		if (!_windowed) {
			close();
		}
		Window::ShowNewForwardMessagesBox(active.front(), { 1, id }, false, false, []{});
	}
}

void OverlayWidget::deleteMedia() {
	if (_stories) {
		_stories->deleteRequested();
		return;
	} else if (!_session) {
		return;
	}

	const auto session = _session;
	const auto weakSession = base::make_weak(session);
	const auto photo = _photo;
	const auto messageId = _message ? _message->fullId() : FullMsgId();
	const auto deletingPeerPhoto = [&] {
		if (!_message) {
			return true;
		} else if (_photo && _history) {
			if (_history->peer->userpicPhotoId() == _photo->id) {
				return _firstOpenedPeerPhoto;
			}
		}
		return false;
	}();
	close();

	if (const auto window = findWindow()) {
		const auto strong = weakSession.get();
		const auto message = strong
			? strong->data().message(messageId)
			: nullptr;
		if (deletingPeerPhoto) {
			if (photo) {
				window->show(
					Ui::MakeConfirmBox({
						.text = tr::lng_delete_photo_sure(),
						.confirmed = crl::guard(_widget, [=] {
							session->api().peerPhoto().clear(photo);
							window->hideLayer();
						}),
						.confirmText = tr::lng_box_delete(),
					}),
					Ui::LayerOption::CloseOther);
			}
		} else if (message) {
			const auto list = HistoryItemsList{ message };
			if (CanCreateModerateMessagesBox(list)) {
				const auto opt = DefaultModerateMessagesBoxOptions();
				window->show(
					Box(
						CreateModerateMessagesBox,
						ModerateMessagesBoxEntry{ .items = list },
						nullptr,
						opt),
					Ui::LayerOption::CloseOther);
			} else {
				window->show(
					Box<DeleteMessagesBox>(message),
					Ui::LayerOption::CloseOther);
			}
		}
	}
}

void OverlayWidget::showMediaOverview() {
	if (_menu) {
		_menu->hideMenu(true);
	}
	update();
	if (const auto overviewType = computeOverviewType()) {
		if (!_windowed) {
			close();
		}
		if (SharedMediaOverviewType(*overviewType)) {
			if (const auto window = findWindow()) {
				const auto topic = _topicRootId
					? _history->peer->forumTopicFor(_topicRootId)
					: nullptr;
				const auto sublist = _monoforumPeerId
					? _history->peer->monoforumSublistFor(_monoforumPeerId)
					: nullptr;
				if (_topicRootId && !topic) {
					return;
				} else if (_monoforumPeerId && !sublist) {
					return;
				}
				window->showSection(_topicRootId
					? std::make_shared<Info::Memento>(
						topic,
						Info::Section(*overviewType))
					: _monoforumPeerId
					? std::make_shared<Info::Memento>(
						sublist,
						Info::Section(*overviewType))
					: std::make_shared<Info::Memento>(
						_history->peer,
						Info::Section(*overviewType)));
			}
		}
	}
}

RecognitionSelection &OverlayWidget::activeRecognition() {
	return _translation->result().success
		? _translation->selection()
		: _recognition;
}

RecognitionPosition OverlayWidget::recognitionPositionAt(QPoint position) {
	return recognitionInteractive()
		? activeRecognition().positionAt(
			position,
			finalContentRect(),
			_rotation,
			false)
		: RecognitionPosition();
}

bool OverlayWidget::recognitionInteractive() const {
	return _showRecognitionResults || _translation->result().success;
}

void OverlayWidget::translateRecognition(std::vector<RecognitionSpan> spans) {
	if (!_session || _recognitionResult.items.empty()) {
		return;
	}
	clearRecognitionSelection();
	_showRecognitionResults = false;
	_recognitionAnimation.stop();
	_translation->translate(
		_session,
		_history,
		std::move(spans),
		crl::guard(_widget, [=](QString text) {
			uiShow()->showToast(std::move(text));
		}),
		crl::guard(_widget, [=] { update(); }));
}

void OverlayWidget::recognize() {
	_translation->clear();
	_showRecognitionResults = !_showRecognitionResults;
	if (!_showRecognitionResults) {
		clearRecognitionSelection();
	}
	_recognitionAnimation.start(
		[=] { update(); },
		_showRecognitionResults ? 0. : 1.,
		_showRecognitionResults ? 1. : 0.,
		st::widgetFadeDuration);
}

void OverlayWidget::draw() {
	if (!_session) {
		return;
	}
	const auto photoId = _photo ? _photo->id : PhotoId();
	const auto documentId = (_document && _document->isImage())
		? _document->id
		: DocumentId();
	if (!photoId && !documentId) {
		return;
	}
	_session->data().requestDrawToReply({
		_message ? _message->fullId() : FullMsgId(),
		photoId,
		documentId,
	});
	close();
}

void OverlayWidget::copyMedia() {
	if (showCopyMediaRestriction()) {
		return;
	}
	if (_dropdown) {
		_dropdown->hideMenu();
	}
	if (_document) {
		const auto filepath = _document->filepath(true);
		auto image = transformedShownContent();
		if (!image.isNull() || !filepath.isEmpty()) {
			auto mime = std::make_unique<QMimeData>();
			if (!image.isNull()) {
				mime->setImageData(std::move(image));
			}
			if (!filepath.isEmpty() && !videoShown()) {
				mime->setUrls({ QUrl::fromLocalFile(filepath) });
				KUrlMimeData::exportUrlsToPortal(mime.get());
			}
			QGuiApplication::clipboard()->setMimeData(mime.release());
		}
	} else if (_photo && _photoMedia->loaded()) {
		_photoMedia->setToClipboard();
	}
}

void OverlayWidget::showAttachedStickers() {
	if (!_session) {
		return;
	}
	const auto &active = _session->windows();
	if (active.empty()) {
		return;
	}
	const auto window = active.front();
	auto &attachedStickers = _session->api().attachedStickers();
	if (_photo) {
		attachedStickers.requestAttachedStickerSets(window, _photo);
	} else if (_document) {
		attachedStickers.requestAttachedStickerSets(window, _document);
	} else {
		return;
	}
	if (!_windowed) {
		close();
	}
}

auto OverlayWidget::sharedMediaType() const
-> std::optional<SharedMediaType> {
	using Type = SharedMediaType;
	if (_message) {
		if (const auto media = _message->media()) {
			if (media->webpage() || media->invoice()) {
				return std::nullopt;
			} else if (const auto poll = media->poll()) {
				const auto isPollMedia = [&](const auto &item) {
					return IsPollAnswerMediaItem(poll, item)
						|| (PollInputMediaItem(poll->solutionMedia)
							== item);
				};
				if ((_photo
						&& isPollMedia(WebPageCollage::Item(_photo)))
					|| (_document
						&& isPollMedia(
							WebPageCollage::Item(_document)))) {
					return std::nullopt;
				}
			}
		}
		if (_photo) {
			if (_message->isService()) {
				return Type::ChatPhoto;
			}
			return Type::PhotoVideo;
		} else if (_document) {
			if (_document->isGifv()) {
				return Type::GIF;
			} else if (_document->isVideoFile()) {
				return Type::PhotoVideo;
			}
			return Type::File;
		}
	}
	return std::nullopt;
}

auto OverlayWidget::sharedMediaKey() const -> std::optional<SharedMediaKey> {
	if (!_message
		&& _peer
		&& !_user
		&& _photo
		&& _peer->userpicPhotoId() == _photo->id) {
		return SharedMediaKey{
			_history->peer->id,
			MsgId(0), // topicRootId
			PeerId(0), // monoforumPeerId
			_migrated ? _migrated->peer->id : 0,
			SharedMediaType::ChatPhoto,
			_photo
		};
	}
	if (!_message) {
		return std::nullopt;
	}
	const auto isScheduled = _message->isScheduled();
	const auto keyForType = [&](SharedMediaType type) -> SharedMediaKey {
		return {
			_history->peer->id,
			(isScheduled
				? SparseIdsMergedSlice::kScheduledTopicId
				: _topicRootId),
			(isScheduled ? PeerId() : _monoforumPeerId),
			_migrated ? _migrated->peer->id : 0,
			type,
			(_message->history() == _history
				? _message->id
				: (_message->id - ServerMaxMsgId))
		};
	};
	if (!_message->isRegular()
		&& (!isScheduled || _message->isSending() || _message->hasFailed())) {
		return std::nullopt;
	}
	return sharedMediaType() | keyForType;
}

Data::FileOrigin OverlayWidget::fileOrigin() const {
	if (_openFileOrigin) {
		return _openFileOrigin;
	} else if (_stories) {
		return _stories->fileOrigin();
	} else if (_message) {
		return _message->fullId();
	} else if (_photo && _user) {
		const auto dominated = (_user->hasPersonalPhoto()
				&& _photo->id == _user->userpicPhotoId())
			|| SyncUserFallbackPhotoViewer(_user) == _photo->id;
		if (dominated) {
			return Data::FileOriginFullUser(peerToUser(_user->id));
		}
		return Data::FileOriginUserPhoto(peerToUser(_user->id), _photo->id);
	} else if (_photo && _peer && _peer->userpicPhotoId() == _photo->id) {
		return Data::FileOriginPeerPhoto(_peer->id);
	}
	return Data::FileOrigin();
}

Data::FileOrigin OverlayWidget::fileOrigin(const Entity &entity) const {
	if (_gallery) {
		return _openFileOrigin;
	} else if (const auto item = entity.item) {
		return item->fullId();
	} else if (!v::is<not_null<PhotoData*>>(entity.data)) {
		return Data::FileOrigin();
	}
	const auto photo = v::get<not_null<PhotoData*>>(entity.data);
	if (_user) {
		const auto dominated = (_user->hasPersonalPhoto()
				&& photo->id == _user->userpicPhotoId())
			|| SyncUserFallbackPhotoViewer(_user) == photo->id;
		if (dominated) {
			return Data::FileOriginFullUser(peerToUser(_user->id));
		}
		return Data::FileOriginUserPhoto(peerToUser(_user->id), photo->id);
	} else if (_peer && _peer->userpicPhotoId() == photo->id) {
		return Data::FileOriginPeerPhoto(_peer->id);
	}
	return Data::FileOrigin();
}

bool OverlayWidget::validSharedMedia() const {
	if (auto key = sharedMediaKey()) {
		if (!_sharedMedia) {
			return false;
		}
		using Key = SharedMediaWithLastSlice::Key;
		auto inSameDomain = [](const Key &a, const Key &b) {
			return (a.type == b.type)
				&& (a.peerId == b.peerId)
				&& (a.topicRootId == b.topicRootId)
				&& (a.migratedPeerId == b.migratedPeerId);
		};
		auto countDistanceInData = [&](const Key &a, const Key &b) {
			return [&](const SharedMediaWithLastSlice &data) {
				return inSameDomain(a, b)
					? data.distance(a, b)
					: std::optional<int>();
			};
		};

		if (key == _sharedMedia->key) {
			return true;
		} else if (!_sharedMediaDataKey
			|| _sharedMedia->key != *_sharedMediaDataKey) {
			return false;
		}
		auto distance = _sharedMediaData
			| countDistanceInData(*key, _sharedMedia->key)
			| func::abs;
		if (distance) {
			return (*distance < kIdsPreloadAfter);
		}
	}
	return (_sharedMedia == nullptr);
}

void OverlayWidget::validateSharedMedia() {
	if (const auto key = sharedMediaKey()) {
		Assert(_history != nullptr);

		_sharedMedia = std::make_unique<SharedMedia>(*key);
		auto viewer = (key->type == SharedMediaType::ChatPhoto)
			? SharedMediaWithLastReversedViewer
			: SharedMediaWithLastViewer;
		viewer(
			&_history->session(),
			*key,
			kIdsLimit,
			kIdsLimit
		) | rpl::on_next([this](
				SharedMediaWithLastSlice &&update) {
			handleSharedMediaUpdate(std::move(update));
		}, _sharedMedia->lifetime);
	} else {
		_sharedMedia = nullptr;
		_sharedMediaData = std::nullopt;
		_sharedMediaDataKey = std::nullopt;
	}
}

void OverlayWidget::handleSharedMediaUpdate(SharedMediaWithLastSlice &&update) {
	if ((!_photo && !_document) || !_sharedMedia) {
		_sharedMediaData = std::nullopt;
		_sharedMediaDataKey = std::nullopt;
	} else {
		_sharedMediaData = std::move(update);
		_sharedMediaDataKey = _sharedMedia->key;
	}
	findCurrent();
	updateControls();
	preloadData(0);
}

std::optional<OverlayWidget::UserPhotosKey> OverlayWidget::userPhotosKey() const {
	if (!_message && _user && _photo) {
		return UserPhotosKey{ peerToUser(_user->id), _photo->id };
	}
	return std::nullopt;
}

bool OverlayWidget::validUserPhotos() const {
	if (const auto key = userPhotosKey()) {
		if (!_userPhotos) {
			return false;
		}
		const auto countDistanceInData = [](const auto &a, const auto &b) {
			return [&](const UserPhotosSlice &data) {
				return data.distance(a, b);
			};
		};

		const auto distance = (key == _userPhotos->key) ? 0 :
			_userPhotosData
			| countDistanceInData(*key, _userPhotos->key)
			| func::abs;
		if (distance) {
			return (*distance < kIdsPreloadAfter);
		}
	}
	return (_userPhotos == nullptr);
}

void OverlayWidget::validateUserPhotos() {
	if (const auto key = userPhotosKey()) {
		Assert(_user != nullptr);

		_userPhotos = std::make_unique<UserPhotos>(*key);
		UserPhotosReversedViewer(
			&_user->session(),
			*key,
			kIdsLimit,
			kIdsLimit
		) | rpl::on_next([this](
				UserPhotosSlice &&update) {
			handleUserPhotosUpdate(std::move(update));
		}, _userPhotos->lifetime);
	} else {
		_userPhotos = nullptr;
		_userPhotosData = std::nullopt;
	}
}

void OverlayWidget::handleUserPhotosUpdate(UserPhotosSlice &&update) {
	if (!_photo || !_userPhotos) {
		_userPhotosData = std::nullopt;
	} else {
		_userPhotosData = std::move(update);
	}
	findCurrent();
	updateControls();
	preloadData(0);
}

auto OverlayWidget::instantViewMediaKey() const
-> std::optional<InstantViewItem> {
	if (_videoCoverDocument) {
		return InstantViewItem(_videoCoverDocument);
	} else if (_photo) {
		return InstantViewItem(_photo);
	} else if (_document) {
		return InstantViewItem(_document);
	}
	return std::nullopt;
}

bool OverlayWidget::validInstantViewMedia() const {
	if (const auto key = instantViewMediaKey()) {
		if (!_instantViewMedia || (_instantViewMedia->item != _message)) {
			return false;
		}
		if (*key == _instantViewMedia->key) {
			return true;
		} else if (_instantViewMediaData) {
			const auto &items = *_instantViewMediaData;
			if (ranges::find(items, *key) != end(items)
				&& ranges::find(items, _instantViewMedia->key) != end(items)) {
				return true;
			}
		}
	}
	return (_instantViewMedia == nullptr);
}

void OverlayWidget::validateInstantViewMedia() {
	if (_message) {
		if (const auto media = _message->Get<HistoryMessageMediaForInstantView>()) {
			if (const auto key = instantViewMediaKey()) {
				const auto i = ranges::find(media->items, *key);
				if (i != end(media->items)) {
					_instantViewMedia = std::make_unique<InstantViewMedia>(
						_message,
						*key);
					_instantViewMediaData = media->items;
					return;
				}
			}
		}
	}
	_instantViewMedia = nullptr;
	_instantViewMediaData = std::nullopt;
}

std::optional<OverlayWidget::CollageKey> OverlayWidget::collageKey() const {
	const auto photo = _videoCoverDocument ? nullptr : _photo;
	const auto document = _videoCoverDocument
		? _videoCoverDocument
		: _document;
	if (_message) {
		if (const auto media = _message->media()) {
			if (const auto page = media->webpage()) {
				for (const auto &item : page->collage.items) {
					if (item == photo || item == document) {
						return item;
					}
				}
			} else if (const auto invoice = media->invoice()) {
				for (const auto &item : invoice->extendedMedia) {
					if (photo && item->photo() == photo) {
						return photo;
					} else if (document && item->document() == document) {
						return document;
					}
				}
			} else if (const auto poll = media->poll()) {
				if (photo
					&& IsPollAnswerMediaItem(
						poll,
						WebPageCollage::Item(photo))) {
					return photo;
				} else if (document
					&& IsPollAnswerMediaItem(
						poll,
						WebPageCollage::Item(document))) {
					return document;
				}
			}
		}
	}
	return std::nullopt;
}

bool OverlayWidget::validCollage() const {
	if (const auto key = collageKey()) {
		if (!_collage) {
			return false;
		}

		if (key == _collage->key) {
			return true;
		} else if (_collageData) {
			const auto &items = _collageData->items;
			if (ranges::find(items, *key) != end(items)
				&& ranges::find(items, _collage->key) != end(items)) {
				return true;
			}
		}
	}
	return (_collage == nullptr);
}

void OverlayWidget::validateCollage() {
	if (const auto key = collageKey()) {
		_collage = std::make_unique<Collage>(*key);
		_collageData = WebPageCollage();
		if (_message) {
			if (const auto media = _message->media()) {
				if (const auto page = media->webpage()) {
					_collageData = page->collage;
				} else if (const auto invoice = media->invoice()) {
					auto &data = *_collageData;
					data.items.reserve(invoice->extendedMedia.size());
					for (const auto &item : invoice->extendedMedia) {
						if (const auto photo = item->photo()) {
							data.items.push_back(photo);
						} else if (const auto document = item->document()) {
							data.items.push_back(document);
						}
					}
				} else if (const auto poll = media->poll()) {
					_collageData = PollAnswersCollage(poll);
				}
			}
		}
	} else {
		_collage = nullptr;
		_collageData = std::nullopt;
	}
}

void OverlayWidget::refreshMediaViewer() {
	if (!validInstantViewMedia()) {
		validateInstantViewMedia();
	}
	if (_instantViewMediaData) {
		_sharedMedia = nullptr;
		_sharedMediaData = std::nullopt;
		_sharedMediaDataKey = std::nullopt;
	} else if (!validSharedMedia()) {
		validateSharedMedia();
	}
	if (!validUserPhotos()) {
		validateUserPhotos();
	}
	if (!validCollage()) {
		validateCollage();
	}
	findCurrent();
	updateControls();
}

void OverlayWidget::refreshFromLabel() {
	if (_message) {
		_from = _message->originalSender();
		if (const auto info = _message->originalHiddenSenderInfo()) {
			_fromName = info->name;
		} else {
			Assert(_from != nullptr);
			const auto from = _from->migrateTo()
				? _from->migrateTo()
				: _from;
			_fromName = from->name();
		}
	} else {
		_from = _user;
		_fromName = _user ? _user->name() : QString();
	}
}

void OverlayWidget::refreshCaption() {
	_caption = Ui::Text::String();
	const auto caption = [&] {
		if (_stories) {
			return StripQuoteEntities(_stories->captionText());
		} else if (_message) {
			if (const auto caption = InstantViewMediaCaption(
					_message,
					_videoCoverDocument ? nullptr : _photo,
					_videoCoverDocument ? _videoCoverDocument : _document)) {
				return *caption;
			}
			if (const auto media = _message->media()) {
				if (media->webpage()) {
					if (_message->isSponsored()) {
						return TextWithEntities()
							.append(tr::bold(media->webpage()->title))
							.append('\n')
							.append(media->webpage()->description);
					}
					return TextWithEntities();
				} else if (const auto poll = media->poll()) {
					const auto current = _videoCoverDocument
						? WebPageCollage::Item(_videoCoverDocument)
						: _photo
						? WebPageCollage::Item(_photo)
						: WebPageCollage::Item(_document);
					for (const auto &answer : poll->answers) {
						const auto candidate = PollAnswerMediaItem(answer);
						if (candidate && (*candidate == current)) {
							return answer.text;
						}
					}
					const auto solution = PollInputMediaItem(
						poll->solutionMedia);
					if (solution && (*solution == current)) {
						return poll->solution;
					}
					return TextWithEntities();
				}
			}
			return _message->translatedText();
		}
		return TextWithEntities();
	}();
	if (caption.text.isEmpty()) {
		if (_streamed && _streamed->controls) {
			_streamed->controls->setTimestamps({});
			refreshClipControllerGeometry();
		}
		return;
	}

	using namespace HistoryView;
	_caption = Ui::Text::String(st::msgMinWidth);
	const auto duration = (_streamed && _document && _message)
		? DurationForTimestampLinks(_document)
		: 0;
	const auto base = duration
		? TimestampLinkBase(_document, _message->fullId())
		: QString();
	const auto captionRepaint = [=] {
		if (_fullScreenVideo || !_controlsOpacity.current()) {
			return;
		}
		update(captionGeometry());
	};
	const auto context = Core::TextContext({
		.session = (_stories
			? _storiesSession
			: &_message->history()->session()),
		.repaint = captionRepaint,
	});
	auto captionText = base.isEmpty()
		? caption
		: AddTimestampLinks(caption, duration, base);
	refreshTimestampDividers(captionText, duration);
	if (lightboxStyle()) {
		// 窗口内查看器不显示说明文字，时间戳仍用于视频进度条分段。
		_caption = Ui::Text::String();
		return;
	}
	_caption.setMarkedText(
		st::mediaviewCaptionStyle,
		std::move(captionText),
		(_message
			? Ui::ItemTextOptions(_message)
			: Ui::ItemTextDefaultOptions()),
		context);
	if (_caption.hasSpoilers()) {
		const auto weak = base::make_weak(widget());
		_caption.setSpoilerLinkFilter([=](const ClickContext &context) {
			return (weak != nullptr);
		});
	}
	if (_caption.hasCollapsedBlockquots()) {
		_caption.setBlockquoteExpandCallback(crl::guard(_widget, [=](
				int index,
				bool expanded) {
			const auto wasGeometry = captionGeometry();
			refreshCaptionGeometry();
			update(wasGeometry.united(captionGeometry()));
		}));
	}
}

void OverlayWidget::refreshTimestampDividers(
		const TextWithEntities &caption,
		TimeId duration) {
	if (!_streamed || !_streamed->controls || duration <= 0) {
		return;
	}
	using Data = PlaybackControls::TimestampData;
	auto timestamps = std::vector<Data>();
	for (const auto &entity : caption.entities) {
		if (entity.type() != EntityType::CustomUrl
			|| !entity.data().startsWith(
				u"internal:media_timestamp"_q)) {
			continue;
		}
		const auto tPos = entity.data().lastIndexOf(u"&t="_q);
		if (tPos < 0) {
			continue;
		}
		auto ok = false;
		const auto time = entity.data().mid(tPos + 3).toInt(&ok);
		if (!ok || time < 0 || time > duration) {
			continue;
		}
		const auto offset = entity.offset();
		const auto atLineStart = (offset == 0)
			|| (caption.text[offset - 1] == '\n');
		auto label = QString();
		if (atLineStart) {
			const auto entityEnd = offset + entity.length();
			const auto nl = caption.text.indexOf('\n', entityEnd);
			const auto lineEnd = (nl >= 0)
				? nl
				: caption.text.size();
			label = caption.text.mid(
				entityEnd,
				lineEnd - entityEnd).trimmed();
			if (label.startsWith(u"- "_q)) {
				label = label.mid(2).trimmed();
			} else if (label.startsWith(u"-"_q)) {
				label = label.mid(1).trimmed();
			}
		}
		timestamps.push_back({
			.position = float64(time) / duration,
			.label = std::move(label),
		});
	}
	_streamed->controls->setTimestamps(std::move(timestamps));
	refreshClipControllerGeometry();
}

void OverlayWidget::refreshGroupThumbs() {
	const auto existed = (_groupThumbs != nullptr);
	const auto compact = lightboxStyle();
	if (_index && _instantViewMediaData) {
		const auto messageId = _message ? _message->fullId() : FullMsgId();
		View::GroupThumbs::Refresh(
			_session,
			_groupThumbs,
			{ messageId, &*_instantViewMediaData },
			*_index,
			_groupThumbsAvailableWidth,
			compact);
	} else if (_index && _sharedMediaData && compact) {
		// 窗口内样式的缩略图条连起整个对话的媒体，不只是当前相册。
		View::GroupThumbs::Refresh(
			_session,
			_groupThumbs,
			View::GroupThumbs::ChatMediaSlice{ &*_sharedMediaData },
			*_index,
			_groupThumbsAvailableWidth,
			compact);
	} else if (_index && _sharedMediaData) {
		View::GroupThumbs::Refresh(
			_session,
			_groupThumbs,
			*_sharedMediaData,
			*_index,
			_groupThumbsAvailableWidth);
	} else if (_index && _userPhotosData) {
		View::GroupThumbs::Refresh(
			_session,
			_groupThumbs,
			*_userPhotosData,
			*_index,
			_groupThumbsAvailableWidth,
			compact);
	} else if (_index && _collageData) {
		const auto messageId = _message ? _message->fullId() : FullMsgId();
		View::GroupThumbs::Refresh(
			_session,
			_groupThumbs,
			{ messageId, &*_collageData },
			*_index,
			_groupThumbsAvailableWidth,
			compact);
	} else if (_groupThumbs) {
		_groupThumbs->clear();
		_groupThumbs->resizeToWidth(_groupThumbsAvailableWidth);
	}
	if (_groupThumbs && compact) {
		_groupThumbs->setCounter((_fullIndex && _fullCount)
			? u"%1 / %2"_q.arg(*_fullIndex + 1).arg(*_fullCount)
			: QString());
	}
	if (_groupThumbs && !existed) {
		initGroupThumbs();
	}
}

void OverlayWidget::initGroupThumbs() {
	Expects(_groupThumbs != nullptr);

	_groupThumbs->updateRequests(
	) | rpl::on_next([this](QRect rect) {
		const auto shift = (width() / 2);
		_groupThumbsRect = QRect(
			shift + rect.x(),
			_groupThumbsTop,
			rect.width(),
			_groupThumbs->height());
		update(_groupThumbsRect);
	}, _groupThumbs->lifetime());

	_groupThumbs->activateRequests(
	) | rpl::on_next([this](View::GroupThumbs::Key key) {
		using CollageKey = View::GroupThumbs::CollageKey;
		using InstantViewKey = View::GroupThumbs::InstantViewKey;
		if (const auto photoId = std::get_if<PhotoId>(&key)) {
			const auto photo = _session->data().photo(*photoId);
			moveToEntity({ photo, nullptr });
		} else if (const auto itemId = std::get_if<FullMsgId>(&key)) {
			moveToEntity(entityForItemId(*itemId));
		} else if (const auto collageKey = std::get_if<CollageKey>(&key)) {
			if (_collageData) {
				moveToEntity(entityForCollage(collageKey->index));
			}
		} else if (const auto instantViewKey = std::get_if<InstantViewKey>(&key)) {
			if (_instantViewMediaData) {
				moveToEntity(entityForInstantViewMedia(instantViewKey->index));
			}
		}
	}, _groupThumbs->lifetime());

	_groupThumbsRect = QRect(
		_groupThumbsLeft,
		_groupThumbsTop,
		width() - 2 * _groupThumbsLeft,
		height() - _groupThumbsTop);
}

void OverlayWidget::clearControlsState() {
	_saveMsgAnimation.stop();
	_saveMsgTimer.cancel();
	_loadRequest = 0;
	_over = _down = Over::None;
	_pressed = false;
	_dragging = 0;
	clearDragOvershoot();
	setCursor(style::cur_default);
	if (!_animations.empty()) {
		_animations.clear();
		_stateAnimation.stop();
	}
	if (!_animationOpacities.empty()) {
		_animationOpacities.clear();
	}
}

not_null<QWindow*> OverlayWidget::window() const {
	return _window->windowHandle();
}

int OverlayWidget::width() const {
	return _body->width();
}

int OverlayWidget::height() const {
	return _body->height();
}

void OverlayWidget::update() {
	updateStoryCaptionLayer();
	_widget->update();
}

void OverlayWidget::update(const QRegion &region) {
	updateStoryCaptionLayer();
	_widget->update(region);
}

bool OverlayWidget::isActive() const {
	return !isHidden() && !isMinimized() && _body->window()->isActiveWindow();
}

bool OverlayWidget::isHidden() const {
	return _embeddedHost ? _body->isHidden() : _window->isHidden();
}

bool OverlayWidget::isMinimized() const {
	return _body->window()->isMinimized();
}

bool OverlayWidget::isFullScreen() const {
	// 窗口内模式同样盖住主窗口，打开链接等跳转前需要关闭查看器。
	return _fullscreen || _viewerHost || _embeddedHost;
}

not_null<QWidget*> OverlayWidget::widget() const {
	return _widget;
}

void OverlayWidget::hide() {
	if (_embeddedHost) {
		clearBeforeHide();
		_body->hide();
		toggleApplicationEventFilter(false);
		clearAfterHide();
		_embeddedHost->restoreFocus();
		return;
	}
	clearBeforeHide();
	applyHideWindowWorkaround();
	_window->hide();
	if (Platform::IsWayland()) {
		if (const auto handle = _window->windowHandle()) {
			handle->destroy();
		}
	}
}

void OverlayWidget::setCursor(style::cursor cursor) {
	_widget->setCursor(cursor);
}

void OverlayWidget::setFocus() {
	_body->setFocus();
}

bool OverlayWidget::takeFocusFrom(not_null<QWidget*> window) const {
	if (_embeddedHost) {
		return !isHidden() && _embeddedHost->hosts(window);
	}
	if (inWindowShown()) {
		return !isHidden() && _viewerHost->hosts(window);
	}
	return _fullscreen
		&& !isHidden()
		&& !isMinimized()
		&& (_window->screen() == window->screen());
}

void OverlayWidget::activate() {
	if (_embeddedHost) {
		_embeddedHost->activate();
		setFocus();
		return;
	}
	_window->raise();
	_window->activateWindow();
	setFocus();
	QApplication::setActiveWindow(_window);
	setFocus();

	ExtrasFeatures::StreamerMode::refreshWidgetWindow(_window);
}

void OverlayWidget::show(OpenRequest request) {
	if (request.embeddedHostRequested()
		&& (!request.embeddedHost() || !request.embeddedHost()->isVisible())) {
		return;
	}
	const auto requestedHost = request.embeddedHostRequested()
		? request.embeddedHost()->window()
		: nullptr;
	const auto sameEmbeddedHost = requestedHost
		&& ((_embeddedHost && _embeddedHost->hosts(requestedHost))
			|| (_viewerHost && _viewerHost->hosts(requestedHost)));
	if (!isHidden()
		&& (request.embeddedHostRequested() || _embeddedHost)
		&& !sameEmbeddedHost) {
		hide();
	}
	const auto story = request.story();
	const auto document = story ? story->document() : request.document();
	const auto photo = story ? story->photo() : request.photo();
	const auto call = story ? story->call() : request.call();
	const auto contextItem = request.item();
	const auto contextPeer = request.peer();
	const auto contextTopicRootId = request.topicRootId();
	const auto contextMonoforumPeerId = request.monoforumPeerId();
	_drawButtonEnabled = request.showDrawButton();
	if (_hidingAnimated) {
		// 收起动画中又要打开，先立即完成收起。
		_showAnimation.stop();
		finishHideAnimation();
	}
	if (!request.continueStreaming() && !request.startTime() && !_reShow) {
		if (_message
			&& (_message == contextItem)
			&& (_videoCoverDocument == request.videoCoverDocument())) {
			return close();
		} else if (_user && (_user == contextPeer)) {
			if ((_photo && (_photo == photo))
				|| (_document && (_document == document))) {
				return close();
			}
		}
	}
	const auto continuing = !story
		&& !request.gallery()
		&& _document
		&& (_document == document)
		&& (_message == contextItem);
	const auto screenshotProtected = (continuing && _screenshotProtected)
		|| (request.continueStreaming()
			&& _pip
			&& _pip->screenshotProtected);
	if (isHidden()) {
		prepareOpenMode(request);
	}
	if ((isHidden() || isMinimized()) && !_embeddedHost) {
		// Count top notch on macOS before counting geometry.
		_helper->beforeShow(_fullscreen);
	}
	if (_cachedShow) {
		_cachedShow->showOrHideBoxOrLayer(
			v::null,
			Ui::LayerOption::CloseOther,
			anim::type::instant);
	}
	_gallery = nullptr;
	_openFileOrigin = {};
	if (photo) {
		if (contextItem && contextPeer) {
			return;
		}
		setSession(&photo->session());
		_videoCoverDocument = request.videoCoverDocument();
		_viewingVideoCovers = (_videoCoverDocument != nullptr);

		if (story) {
			setContext(StoriesContext{
				story->peer(),
				story->id(),
				request.storiesContext(),
			});
		} else if (contextPeer) {
			setContext(contextPeer);
		} else if (contextItem) {
			setContext(ItemContext{
				contextItem,
				contextTopicRootId,
				contextMonoforumPeerId,
			});
		} else {
			setContext(v::null);
		}

		clearControlsState();
		_firstOpenedPeerPhoto = (contextPeer != nullptr);
		_openFileOrigin = request.fileOrigin();
		_gallery = request.gallery();
		if (_gallery) {
			prepareBotPreview(request.galleryIndex());
		}
		assignMediaPointer(photo);

		displayPhoto(photo);
		preloadData(0);
		activateControls();
	} else if (continuing
		&& (request.startTime() == 0)
		&& _streamed
		&& !_streamed->instance.player().failed()) {
		_streamingStartPaused = false;
		restartAtSeekPosition(0);
		displayFinished(anim::activation::normal);
		activateControls();
	} else if (story || document || call) {
		setSession(document
			? &document->session()
			: story
			? &story->session()
			: &call->session());
		_viewingVideoCovers = false;

		if (story) {
			setContext(StoriesContext{
				story->peer(),
				story->id(),
				request.storiesContext(),
			});
		} else if (contextItem) {
			setContext(ItemContext{
				contextItem,
				contextTopicRootId,
				contextMonoforumPeerId,
			});
		} else {
			setContext(v::null);
		}

		clearControlsState();
		_openFileOrigin = request.fileOrigin();
		_gallery = request.gallery();
		if (_gallery) {
			prepareBotPreview(request.galleryIndex());
		}

		_streamingStartPaused = false;
		if (call) {
			_callLinkSlug = request.callLinkSlug();
			_callJoinMessageId = request.callJoinMessageId();
			displayVideoStream(call, anim::activation::normal);
		} else {
			displayDocument(
				document,
				anim::activation::normal,
				screenshotProtected,
				(request.cloudTheme()
					? *request.cloudTheme()
					: Data::CloudTheme()),
				StartStreaming(
					request.continueStreaming(),
					request.startTime().value_or(0)));
		}
		if (!isHidden()) {
			preloadData(0);
			activateControls();
		}
	}
	if (const auto controller = request.controller()) {
		_openedFrom = base::make_weak(&controller->window());
	}
}

void OverlayWidget::displayPhoto(
		not_null<PhotoData*> photo,
		anim::activation activation,
		bool screenshotProtected) {
	if (photo->isNull()) {
		displayDocument(nullptr, activation, screenshotProtected);
		return;
	}
	_touchbarDisplay.fire(TouchBarItemType::Photo);

	clearStreaming();
	refreshScreenshotProtection(screenshotProtected);
	destroyThemePreview();

	_fullScreenVideo = false;
	const auto photoChanged = (_photo != photo);
	assignMediaPointer(photo);
	_rotation = _photo->owner().mediaRotation().get(_photo);
	_radial.stop();
	if (photoChanged) {
		_showRecognitionResults = false;
		_translation->clear();
		_recognitionResult = {};
		_recognitionPendingSessionUniqueId = 0;
		_recognitionPendingPhotoId = 0;
		_recognitionPendingDocumentId = 0;
		_recognitionRetryOnLarge = false;
		clearRecognitionSelection();
	}

	refreshMediaViewer();

	_staticContent = QImage();
	if (!_stories && !_viewingVideoCovers && _photo->videoCanBePlayed()) {
		initStreaming();
	}

	tryStartTextRecognition();

	initSponsoredButton();

	refreshCaption();

	_blurred = true;
	_down = Over::None;
	if (!_staticContent.isNull()) {
		// Video thumbnail.
		const auto size = style::ConvertScale(
			flipSizeByRotation(_staticContent.size()));
		_w = size.width();
		_h = size.height();
	} else {
		auto dimensions = QSize(photo->width(), photo->height());
		if (dimensions.isEmpty()) {
			const auto best = [&]() -> Image* {
				const auto large = _photoMedia->image(
					Data::PhotoSize::Large);
				const auto thumbnail = _photoMedia->image(
					Data::PhotoSize::Thumbnail);
				return large
					? large
					: thumbnail
					? thumbnail
					: _photoMedia->image(Data::PhotoSize::Small);
			}();
			if (best) {
				dimensions = best->size();
			}
		}
		const auto size = style::ConvertScale(
			flipSizeByRotation(dimensions));
		_w = size.width();
		_h = size.height();
	}
	contentSizeChanged();
	refreshFromLabel();
	displayFinished(activation);
}

void OverlayWidget::destroyThemePreview() {
	_themePreviewId = 0;
	_themePreviewShown = false;
	_themePreview.reset();
	_themeApply.destroy();
	_themeCancel.destroy();
	_themeShare.destroy();
}

void OverlayWidget::redisplayContent() {
	if (isHidden() || !_session) {
		return;
	} else if (_photo) {
		displayPhoto(
			_photo,
			anim::activation::background,
			_screenshotProtected);
	} else {
		displayDocument(
			_document,
			anim::activation::background,
			_screenshotProtected);
	}
}

// Empty messages shown as docs: doc can be nullptr.
void OverlayWidget::displayDocument(
		DocumentData *doc,
		anim::activation activation,
		bool screenshotProtected,
		const Data::CloudTheme &cloud,
		const StartStreaming &startStreaming) {
	_fullScreenVideo = false;
	_staticContent = QImage();
	const auto documentChanged = (_document != doc);
	clearStreaming(_document != doc);
	refreshScreenshotProtection(screenshotProtected);
	destroyThemePreview();
	assignMediaPointer(doc);

	_rotation = _document
		? _document->owner().mediaRotation().get(_document)
		: 0;
	_themeCloudData = cloud;
	_radial.stop();
	if (documentChanged) {
		_showRecognitionResults = false;
		_translation->clear();
		_recognitionResult = {};
		_recognitionPendingSessionUniqueId = 0;
		_recognitionPendingPhotoId = 0;
		_recognitionPendingDocumentId = 0;
		_recognitionRetryOnLarge = false;
		clearRecognitionSelection();
	}

	_touchbarDisplay.fire(TouchBarItemType::None);

	refreshMediaViewer();
	if (_document) {
		if (_document->sticker()) {
			if (const auto image = _documentMedia->getStickerLarge()) {
				setStaticContent(image->original());
			} else if (const auto thumbnail = _documentMedia->thumbnail()) {
				setStaticContent(thumbnail->pix(
					BoundDisplaySize(
						_document->dimensions,
						kMaxDisplayImageSize / style::DevicePixelRatio()),
					{ .options = Images::Option::Blur }
				).toImage());
			}
		} else {
			initSponsoredButton();
			if (_documentMedia->canBePlayed()
				&& initStreaming(startStreaming)) {
			} else if (_document->isVideoFile()) {
				_documentMedia->automaticLoad(fileOrigin(), _message);
				initStreamingThumbnail();
			} else if (_document->isTheme()) {
				_documentMedia->automaticLoad(fileOrigin(), _message);
				initThemePreview();
			} else {
				_documentMedia->automaticLoad(fileOrigin(), _message);
				_document->saveFromDataSilent();
				auto &location = _document->location(true);
				if (location.accessEnable()) {
					setStaticContent(PrepareStaticImage({
						.path = location.name(),
					}));
					if (!_staticContent.isNull()) {
						_touchbarDisplay.fire(TouchBarItemType::Photo);
					}
				} else {
					setStaticContent(PrepareStaticImage({
						.content = _documentMedia->bytes(),
					}));
					if (!_staticContent.isNull()) {
						_touchbarDisplay.fire(TouchBarItemType::Photo);
					}
				}
				location.accessDisable();
			}
		}
	}
	refreshCaption();

	tryStartTextRecognition();

	if (documentBubbleShown()) {
		if (_document && _document->hasThumbnail()) {
			_document->loadThumbnail(fileOrigin());
			const auto tw = _documentMedia->thumbnailSize().width();
			const auto th = _documentMedia->thumbnailSize().height();
			if (!tw || !th) {
				_docThumbx = _docThumby = _docThumbw = 0;
			} else if (tw > th) {
				_docThumbw = (tw * st::mediaviewFileIconSize) / th;
				_docThumbx = (_docThumbw - st::mediaviewFileIconSize) / 2;
				_docThumby = 0;
			} else {
				_docThumbw = st::mediaviewFileIconSize;
				_docThumbx = 0;
				_docThumby = ((th * _docThumbw) / tw - st::mediaviewFileIconSize) / 2;
			}
		}

		int32 maxw = st::mediaviewFileSize.width() - st::mediaviewFileIconSize - st::mediaviewFilePadding * 3;

		if (_document) {
			_docName = (_document->type == StickerDocument)
				? tr::lng_in_dlg_sticker(tr::now)
				: (_document->type == AnimatedDocument
					? u"GIF"_q
					: (_document->filename().isEmpty()
						? tr::lng_mediaview_doc_image(tr::now)
						: _document->filename()));
		} else {
			_docName = tr::lng_message_empty(tr::now);
		}
		_docNameWidth = st::mediaviewFileNameFont->width(_docName);
		if (_docNameWidth > maxw) {
			_docName = st::mediaviewFileNameFont->elided(_docName, maxw, Qt::ElideMiddle);
			_docNameWidth = st::mediaviewFileNameFont->width(_docName);
		}
	} else if (_themePreviewShown) {
		updateThemePreviewGeometry();
	} else if (!_staticContent.isNull()) {
		const auto size = style::ConvertScale(
			flipSizeByRotation(_staticContent.size()));
		_w = size.width();
		_h = size.height();
	} else if (videoShown()) {
		const auto contentSize = style::ConvertScale(videoSize());
		_w = contentSize.width();
		_h = contentSize.height();
	}
	contentSizeChanged();
	if (videoShown()) {
		applyVideoSize();
	}
	refreshFromLabel();
	_blurred = false;
	if (_showAsPip && _streamed && _streamed->controls) {
		switchToPip();
	} else {
		displayFinished(activation);
	}
}

// Empty messages shown as docs: doc can be nullptr.
void OverlayWidget::displayVideoStream(
		const std::shared_ptr<Data::GroupCall> &call,
		anim::activation activation) {
	_fullScreenVideo = false;
	_staticContent = QImage();
	clearStreaming(true);
	refreshScreenshotProtection(false);
	destroyThemePreview();
	assignMediaPointer(call);

	_rotation = 0;
	_radial.stop();

	_touchbarDisplay.fire(TouchBarItemType::None);

	contentSizeChanged();
	_blurred = false;
	displayFinished(activation);
}

void OverlayWidget::initSponsoredButton() {
	const auto has = _message && _message->isSponsored() && _session;
	if (has && _sponsoredButton) {
		return;
	} else if (!has && _sponsoredButton) {
		_sponsoredButton = nullptr;
		return;
	} else if (!has && !_sponsoredButton) {
		return;
	}
	const auto sponsoredMessages = &_session->sponsoredMessages();
	const auto fullId = _message->fullId();
	const auto details = sponsoredMessages->lookupDetails(fullId);
	_sponsoredButton = base::make_unique_q<SponsoredButton>(_body);
	_sponsoredButton->setText(details.buttonText);
	_sponsoredButton->setOpacity(1.0);

	_sponsoredButton->setClickedCallback([=, link = details.link] {
		UrlClickHandler::Open(link);
		sponsoredMessages->clicked(fullId, false, true);
		hide();
	});
}

void OverlayWidget::updateThemePreviewGeometry() {
	if (_themePreviewShown) {
		auto previewRect = QRect((width() - st::themePreviewSize.width()) / 2, (height() - st::themePreviewSize.height()) / 2, st::themePreviewSize.width(), st::themePreviewSize.height());
		_themePreviewRect = previewRect.marginsAdded(st::themePreviewMargin);
		if (_themeApply) {
			auto right = std::max(
				width() - _themePreviewRect.x() - _themePreviewRect.width(),
				0)
				+ st::themePreviewMargin.right();
			auto bottom = std::min(
				height(),
				_themePreviewRect.y() + _themePreviewRect.height());
			_themeApply->moveToRight(right, bottom - st::themePreviewMargin.bottom() + (st::themePreviewMargin.bottom() - _themeApply->height()) / 2);
			right += _themeApply->width() + st::themePreviewButtonsSkip;
			_themeCancel->moveToRight(right, _themeApply->y());
			if (_themeShare) {
				_themeShare->moveToLeft(previewRect.x(), _themeApply->y());
			}
		}

		// For context menu event.
		_x = _themePreviewRect.x();
		_y = _themePreviewRect.y();
		_w = _themePreviewRect.width();
		_h = _themePreviewRect.height();
	}
}

void OverlayWidget::displayFinished(anim::activation activation) {
	updateControls();
	if (isHidden()) {
		if (!_embeddedHost) {
			_helper->beforeShow(_fullscreen);
		}
		moveToScreen();
		showAndActivate();
	} else if (activation != anim::activation::background) {
		if (isMinimized()) {
			if (!_embeddedHost) {
				_helper->beforeShow(_fullscreen);
			}
			showAndActivate();
		} else {
			activate();
		}
	}
	_shownMedia = computeShownMedia();
}

void OverlayWidget::showAndActivate() {
	if (_embeddedHost) {
		updateBodyGeometry();
		_body->show();
		_body->raise();
		toggleApplicationEventFilter(true);
		_widget->update();
		activate();
		return;
	}
	// 首次显示会同步绘制，先保持透明，窗口初始化完成后再计时。
	if (_viewerHost && !_stories) {
		prepareShowAnimation();
	}
	_body->show();
	initNormalGeometry();
	if (_windowed || Platform::IsMac()) {
		_wasWindowedMode = false;
	}
	updateGeometry();
	if (_viewerHost) {
		_window->showFullScreen();
		updateGeometryToHost();
		if (!_stories) {
			startShowAnimation();
		}
	} else if (_windowed || Platform::IsMac()) {
		_window->showNormal();
		_wasWindowedMode = true;
	} else if (_fullscreen) {
		_window->showFullScreen();
	} else {
		_window->showMaximized();
	}
	_helper->afterShow(_fullscreen);
	_widget->update();
	activate();
}

void OverlayWidget::initThemePreview() {
	using namespace Window::Theme;

	Assert(_document && _document->isTheme());

	const auto bytes = _documentMedia->bytes();
	auto &location = _document->location();
	if (bytes.isEmpty()
		&& (location.isEmpty() || !location.accessEnable())) {
		return;
	}
	_themePreviewShown = true;

	auto current = CurrentData();
	current.backgroundId = Background()->id();
	current.backgroundImage = Background()->createCurrentImage();
	current.backgroundTiled = Background()->tile();
	current.previewBg = st::themePreviewBg->c;

	const auto &cloudList = _document->session().data().cloudThemes().list();
	const auto i = ranges::find(
		cloudList,
		_document->id,
		&Data::CloudTheme::documentId);
	const auto cloud = (i != end(cloudList)) ? *i : Data::CloudTheme();
	const auto isTrusted = (cloud.documentId != 0);
	const auto fields = [&] {
		auto result = _themeCloudData.id ? _themeCloudData : cloud;
		if (!result.documentId) {
			result.documentId = _document->id;
		}
		return result;
	}();

	const auto weakSession = base::make_weak(&_document->session());
	const auto path = _document->location().name();
	const auto id = _themePreviewId = base::RandomValue<uint64>();
	const auto weak = base::make_weak(_widget);
	crl::async([=, data = std::move(current)]() mutable {
		auto preview = GeneratePreview(
			bytes,
			path,
			fields,
			std::move(data),
			Window::Theme::PreviewType::Extended);
		crl::on_main(weak, [=, result = std::move(preview)]() mutable {
			const auto session = weakSession.get();
			if (id != _themePreviewId || !session) {
				return;
			}
			_themePreviewId = 0;
			_themePreview = std::move(result);
			if (_themePreview) {
				_themeApply.create(
					_body,
					tr::lng_theme_preview_apply(),
					st::themePreviewApplyButton);
				_themeApply->show();
				_themeApply->setClickedCallback([=] {
					const auto &object = Background()->themeObject();
					const auto currentlyIsCustom = !object.cloud.id
						&& !IsEmbeddedTheme(object.pathAbsolute);
					auto preview = std::move(_themePreview);
					close();
					Apply(std::move(preview));
					if (isTrusted && !currentlyIsCustom) {
						KeepApplied();
					}
				});
				_themeCancel.create(
					_body,
					tr::lng_cancel(),
					st::themePreviewCancelButton);
				_themeCancel->show();
				_themeCancel->setClickedCallback([this] { close(); });
				if (const auto slug = _themeCloudData.slug; !slug.isEmpty()) {
					_themeShare.create(
						_body,
						tr::lng_theme_share(),
						st::themePreviewCancelButton);
					_themeShare->show();
					_themeShare->setClickedCallback([=] {
						QGuiApplication::clipboard()->setText(
							session->createInternalLinkFull("addtheme/" + slug));
						uiShow()->showToast({
							.text = {
								tr::lng_background_link_copied(tr::now),
							},
							.iconLottie = u"toast/voip_invite"_q,
							.iconLottieSize = st::toastLottieIconSize,
						});
					});
				} else {
					_themeShare.destroy();
				}
				updateControls();
			}
			update();
		});
	});
	location.accessDisable();
}

not_null<Ui::RpWidget*> OverlayWidget::storiesWrap() {
	return _body;
}

std::shared_ptr<ChatHelpers::Show> OverlayWidget::storiesShow() {
	return uiShow();
}

std::shared_ptr<ChatHelpers::Show> OverlayWidget::uiShow() {
	if (!_cachedShow) {
		_cachedShow = std::make_shared<Show>(this);
	}
	return _cachedShow;
}

auto OverlayWidget::storiesStickerOrEmojiChosen()
-> rpl::producer<ChatHelpers::FileChosen> {
	return _storiesStickerOrEmojiChosen.events();
}

void OverlayWidget::storiesJumpTo(
		not_null<Main::Session*> session,
		FullStoryId id,
		Data::StoriesContext context) {
	Expects(_stories != nullptr);
	Expects(id.valid());

	const auto maybeStory = session->data().stories().lookup(id);
	if (!maybeStory) {
		close();
		return;
	}
	const auto story = *maybeStory;
	setContext(StoriesContext{
		story->peer(),
		story->id(),
		context,
	});
	clearStreaming();
	_streamingStartPaused = false;
	v::match(story->media().data, [&](not_null<PhotoData*> photo) {
		displayPhoto(photo, anim::activation::background);
	}, [&](not_null<DocumentData*> document) {
		displayDocument(document, anim::activation::background);
	}, [&](const std::shared_ptr<Data::GroupCall> &call) {
		displayVideoStream(call, anim::activation::background);
	}, [&](v::null_t) {
		displayDocument(nullptr, anim::activation::background);
	});
}

void OverlayWidget::storiesRedisplay(not_null<Data::Story*> story) {
	Expects(_stories != nullptr);

	clearStreaming();
	_streamingStartPaused = false;
	v::match(story->media().data, [&](not_null<PhotoData*> photo) {
		displayPhoto(photo, anim::activation::background);
	}, [&](not_null<DocumentData*> document) {
		displayDocument(document, anim::activation::background);
	}, [&](const std::shared_ptr<Data::GroupCall> &call) {
		displayVideoStream(call, anim::activation::background);
	}, [&](v::null_t) {
		displayDocument(nullptr, anim::activation::background);
	});
}

not_null<Ui::RpWidget*> OverlayWidget::storiesAreaWrap() {
	return _storyAreaLayer.get();
}

void OverlayWidget::storiesJumpToPreview(int index) {
	const auto delta = index - *_index;
	const auto entity = entityByIndex(index);
	prepareBotPreview(index);
	moveToEntity(entity, delta);
}

void OverlayWidget::prepareBotPreview(int index) {
	Expects(_gallery != nullptr);

	clearStreaming();
	_index = index;
	setStoriesPeer(_gallery->bot);
	const auto video = std::get_if<not_null<DocumentData*>>(
		&_gallery->media[index]);
	_stories->showPreview(
		_gallery->bot,
		video ? video->get() : nullptr,
		index,
		int(_gallery->media.size()));
	if (_dropdown) {
		_dropdown->raise();
	}
}

void OverlayWidget::storiesClose() {
	close();
}

bool OverlayWidget::storiesPaused() {
	return _streamed
		&& !_streamed->instance.player().failed()
		&& !_streamed->instance.player().finished()
		&& _streamed->instance.player().active()
		&& _streamed->instance.player().paused();
}

rpl::producer<bool> OverlayWidget::storiesLayerShown() {
	return _layerBg->layerShownValue();
}

void OverlayWidget::storiesTogglePaused(bool paused) {
	if (!_streamed
		|| _streamed->instance.player().failed()
		|| _streamed->instance.player().finished()
		|| !_streamed->instance.player().active()) {
		return;
	} else if (_streamed->instance.player().paused()) {
		if (!paused) {
			_streamed->instance.resume();
			updatePlaybackState();
			playbackPauseMusic();
		}
	} else if (paused) {
		_streamed->instance.pause();
		updatePlaybackState();
	}
}

float64 OverlayWidget::storiesSiblingOver(Stories::SiblingType type) {
	return (type == Stories::SiblingType::Left)
		? overLevel(Over::LeftStories)
		: overLevel(Over::RightStories);
}

void OverlayWidget::storiesRepaint() {
	update();
}

void OverlayWidget::storiesVolumeToggle() {
	playbackControlsVolumeToggled();
}

void OverlayWidget::storiesVolumeChanged(float64 volume) {
	playbackControlsVolumeChanged(volume);
}

void OverlayWidget::storiesVolumeChangeFinished() {
	playbackControlsVolumeChangeFinished();
}

int OverlayWidget::topNotchSkip() const {
	return _fullscreen ? _topNotchSize : 0;
}

int OverlayWidget::storiesTopNotchSkip() {
	return topNotchSkip();
}

OverlayWidget::Entity OverlayWidget::entityForUserPhotos(int index) const {
	Expects(_userPhotosData.has_value());
	Expects(_session != nullptr);

	if (index < 0 || index >= _userPhotosData->size()) {
		return { v::null, nullptr };
	}
	const auto id = (*_userPhotosData)[index];
	if (const auto photo = _session->data().photo(id)) {
		return { photo, nullptr };
	}
	return { v::null, nullptr };
}

OverlayWidget::Entity OverlayWidget::entityForSharedMedia(int index) const {
	Expects(_sharedMediaData.has_value());

	if (index < 0 || index >= _sharedMediaData->size()) {
		return { v::null, nullptr };
	}
	auto value = (*_sharedMediaData)[index];
	if (const auto photo = std::get_if<not_null<PhotoData*>>(&value)) {
		// Last peer photo.
		return { *photo, nullptr };
	} else if (const auto itemId = std::get_if<FullMsgId>(&value)) {
		return entityForItemId(*itemId);
	}
	return { v::null, nullptr };
}

OverlayWidget::Entity OverlayWidget::entityForInstantViewMedia(int index) const {
	Expects(_instantViewMediaData.has_value());
	Expects(_session != nullptr);

	const auto &items = *_instantViewMediaData;
	if (!_message || index < 0 || index >= items.size()) {
		return { v::null, nullptr };
	}
	if (const auto document = std::get_if<DocumentData*>(&items[index])) {
		return entityForVideoCover({
			*document, _message, _topicRootId, _monoforumPeerId });
	} else if (const auto photo = std::get_if<PhotoData*>(&items[index])) {
		return { *photo, _message, _topicRootId, _monoforumPeerId };
	}
	return { v::null, nullptr };
}

OverlayWidget::Entity OverlayWidget::entityForCollage(int index) const {
	Expects(_collageData.has_value());
	Expects(_session != nullptr);

	const auto &items = _collageData->items;
	if (!_message || index < 0 || index >= items.size()) {
		return { v::null, nullptr };
	}
	if (const auto document = std::get_if<DocumentData*>(&items[index])) {
		return entityForVideoCover({
			*document, _message, _topicRootId, _monoforumPeerId });
	} else if (const auto photo = std::get_if<PhotoData*>(&items[index])) {
		return { *photo, _message, _topicRootId, _monoforumPeerId };
	}
	return { v::null, nullptr };
}

OverlayWidget::Entity OverlayWidget::entityForItemId(const FullMsgId &itemId) const {
	Expects(_session != nullptr);

	if (const auto item = _session->data().message(itemId)) {
		if (const auto media = item->media()) {
			if (const auto photo = media->photo()) {
				return { photo, item, _topicRootId, _monoforumPeerId };
			} else if (const auto document = media->document()) {
				return entityForVideoCover({
					document, item, _topicRootId, _monoforumPeerId });
			}
		}
		return { v::null, item, _topicRootId, _monoforumPeerId };
	}
	return { v::null, nullptr };
}

OverlayWidget::Entity OverlayWidget::entityByIndex(int index) const {
	if (_gallery) {
		if (index >= 0 && index < _gallery->media.size()) {
			const auto entity = [](auto item) {
				return Entity{ item };
			};
			return v::match(_gallery->media[index], entity);
		}
	} else if (_instantViewMediaData) {
		return entityForInstantViewMedia(index);
	} else if (_sharedMediaData) {
		return entityForSharedMedia(index);
	} else if (_userPhotosData) {
		return entityForUserPhotos(index);
	} else if (_collageData) {
		return entityForCollage(index);
	}
	return { v::null, nullptr };
}

void OverlayWidget::setContext(
	std::variant<
		v::null_t,
		ItemContext,
		not_null<PeerData*>,
		StoriesContext> context) {
	_screenshotProtectionLifetime.destroy();
	if (const auto item = std::get_if<ItemContext>(&context)) {
		if (_message != item->item) {
			checkSingleViewMediaBurn();
		}
		_message = item->item;
		_history = _message->history();
		_peer = _history->peer;
		markTimedMediaRead();
		_topicRootId = _peer->isForum() ? item->topicRootId : MsgId();
		_monoforumPeerId = _peer->amMonoforumAdmin()
			? item->monoforumPeerId
			: PeerId();
		setStoriesPeer(nullptr);
	} else if (const auto peer = std::get_if<not_null<PeerData*>>(&context)) {
		_peer = *peer;
		_history = _peer->owner().history(_peer);
		_message = nullptr;
		_topicRootId = MsgId();
		_monoforumPeerId = PeerId();
		setStoriesPeer(nullptr);
	} else if (const auto story = std::get_if<StoriesContext>(&context)) {
		_message = nullptr;
		_topicRootId = MsgId();
		_monoforumPeerId = PeerId();
		_history = nullptr;
		_peer = nullptr;
		setStoriesPeer(story->peer);
		const auto &stories = story->peer->owner().stories();
		const auto maybeStory = stories.lookup(
			{ story->peer->id, story->id });
		if (maybeStory) {
			_stories->show(*maybeStory, story->within);
			if (_dropdown) {
				_dropdown->raise();
			}
		}
	} else {
		_message = nullptr;
		_topicRootId = MsgId();
		_monoforumPeerId = PeerId();
		_history = nullptr;
		_peer = nullptr;
		setStoriesPeer(nullptr);
	}
	_migrated = nullptr;
	if (_history) {
		if (_history->peer->migrateFrom()) {
			_migrated = _history->owner().history(
				_history->peer->migrateFrom());
		} else if (_history->peer->migrateTo()) {
			_migrated = _history;
			_history = _history->owner().history(_history->peer->migrateTo());
		}
	}
	_user = _peer ? _peer->asUser() : nullptr;
	++_displayGeneration;
	if (_history) {
		Data::AllowsForwardingValue(
			_history->peer
		) | rpl::on_next([=] {
			refreshScreenshotProtection(_screenshotProtected);
		}, _screenshotProtectionLifetime);
	} else {
		refreshScreenshotProtection(_screenshotProtected);
	}
	if (_message) {
		_message->history()->owner().itemDataChanges(
		) | rpl::filter(
			rpl::mappers::_1 == _message
		) | rpl::on_next([=] {
			refreshScreenshotProtection(_screenshotProtected);
		}, _screenshotProtectionLifetime);
	}
}

void OverlayWidget::setStoriesPeer(PeerData *peer) {
	const auto session = peer ? &peer->session() : nullptr;
	if (!session && !_storiesSession) {
		Assert(!_stories);
		Assert(!_videoStream);
	} else if (!peer) {
		_videoStream = nullptr;
		_stories = nullptr;
		_storiesSession = nullptr;
		updateStoryCaptionLayer();
		_storiesChanged.fire({});
		updateNavigationControlsGeometry();
	} else if (_storiesSession != session) {
		_videoStream = nullptr;
		_stories = nullptr;
		_storiesSession = session;
		const auto delegate = static_cast<Stories::Delegate*>(this);
		_stories = std::make_unique<Stories::View>(delegate);
		_stories->finalShownGeometryValue(
		) | rpl::skip(1) | rpl::on_next([=] {
			updateControlsGeometry();
		}, _stories->lifetime());
		_storiesChanged.fire({});
	}
}

void OverlayWidget::setSession(not_null<Main::Session*> session) {
	if (_session == session) {
		return;
	}

	clearSession();
	_session = session;
	_window->setWindowIcon(Window::CreateIcon(session));
	ExtrasFeatures::StreamerMode::bindWidgetWindow(
		_window, session->userId().bare, _sessionLifetime);

	session->downloaderTaskFinished(
	) | rpl::on_next([=] {
		if (!isHidden()) {
			updateControls();
			checkForSaveLoaded();
		}
	}, _sessionLifetime);

	session->data().documentLoadProgress(
	) | rpl::filter([=] {
		return !isHidden();
	}) | rpl::on_next([=](not_null<DocumentData*> document) {
		documentUpdated(document);
	}, _sessionLifetime);

	session->data().itemIdChanged(
	) | rpl::on_next([=](const Data::Session::IdChange &change) {
		changingMsgId(change.newId, change.oldId);
	}, _sessionLifetime);

	session->data().itemRemoved(
	) | rpl::filter([=](not_null<const HistoryItem*> item) {
		return (_message == item);
	}) | rpl::on_next([=] {
		const auto media = _message->media();
		if (media
			&& media->ttlSecondsSingleView()
			&& !isHidden()
			&& (_photo || _document)) {
			setContext(v::null);
			updateControls();
		} else {
			refreshScreenshotProtection(_screenshotProtected);
			_message = nullptr;
			if (base::take(_instantViewMedia)) {
				_instantViewMediaData = std::nullopt;
				findCurrent();
			}
			++_displayGeneration;
			updateControls();
			InvokeQueued(_widget, [=, generation = _displayGeneration] {
				if (_displayGeneration == generation) {
					close();
					clearSession();
				}
			});
		}
	}, _sessionLifetime);

	session->data().itemViewRefreshRequest(
	) | rpl::filter([=](not_null<const HistoryItem*> item) {
		return (_message == item) && !isHidden();
	}) | rpl::on_next([=] {
		const auto media = _message->media();
		const auto same = media
			&& ((_photo && media->photo() == _photo)
				|| (_document && media->document() == _document));
		if (same) {
			return;
		}
		const auto playing = _streamed
			&& _document
			&& !_streamed->instance.player().finished();
		if (playing) {
			_ttlDeferredClose = _displayGeneration;
		} else {
			// WHY: a synchronous hide drains queued message destruction
			// before the notifying model has finished using the item.
			InvokeQueued(_widget, [=, generation = _displayGeneration] {
				if (_displayGeneration == generation) {
					close();
				}
			});
		}
	}, _sessionLifetime);

	session->account().sessionChanges(
	) | rpl::on_next([=] {
		clearSession();
	}, _sessionLifetime);
}

bool OverlayWidget::moveToNext(int delta) {
	if (_stories) {
		return _stories->subjumpFor(delta);
	} else if (!_index) {
		return false;
	}
	auto newIndex = *_index + delta;
	auto entity = entityByIndex(newIndex);
	// 没有封面的视频不进入空白页，继续沿原媒体顺序查找。
	while (_viewingVideoCovers && entity.item && v::is_null(entity.data)) {
		newIndex += delta;
		entity = entityByIndex(newIndex);
	}
	return moveToEntity(entity, delta);
}

OverlayWidget::Entity OverlayWidget::entityForVideoCover(Entity entity) const {
	const auto document = std::get_if<not_null<DocumentData*>>(&entity.data);
	if (!_viewingVideoCovers
		|| !document
		|| !(*document)->isVideoFile()
		|| !entity.item) {
		return entity;
	}
	if (!ExtrasVideoCover::hasCover(entity.item, *document)) {
		entity.data = v::null;
		return entity;
	}
	entity.videoCoverDocument = document->get();
	entity.data = ExtrasVideoCover::photoForCover(entity.item, *document);
	return entity;
}

bool OverlayWidget::moveToEntity(const Entity &entity, int preloadDelta) {
	if (v::is_null(entity.data) && (!entity.item || _viewingVideoCovers)) {
		return false;
	}
	if (const auto item = entity.item) {
		setContext(ItemContext{
			item,
			entity.topicRootId,
			entity.monoforumPeerId,
		});
	} else if (_peer) {
		setContext(_peer);
	} else if (!_gallery) {
		setContext(v::null);
	}
	if (!_gallery) {
		clearStreaming();
	}
	_streamingStartPaused = false;
	_videoCoverDocument = entity.videoCoverDocument;
	if (auto photo = std::get_if<not_null<PhotoData*>>(&entity.data)) {
		displayPhoto(*photo);
	} else if (auto document = std::get_if<not_null<DocumentData*>>(&entity.data)) {
		displayDocument(*document);
	} else {
		displayDocument(nullptr);
	}
	preloadData(preloadDelta);
	return true;
}

void OverlayWidget::preloadData(int delta) {
	if (!_index) {
		return;
	}
	auto from = *_index + (delta ? -delta : -1);
	auto till = *_index + (delta ? delta * kPreloadCount : 1);
	if (from > till) std::swap(from, till);

	auto photos = base::flat_set<std::shared_ptr<Data::PhotoMedia>>();
	auto documents = base::flat_set<std::shared_ptr<Data::DocumentMedia>>();
	for (auto index = from; index != till + 1; ++index) {
		auto entity = entityByIndex(index);
		if (auto photo = std::get_if<not_null<PhotoData*>>(&entity.data)) {
			const auto &[i, ok] = photos.emplace((*photo)->createMediaView());
			(*i)->wanted(Data::PhotoSize::Small, fileOrigin(entity));
			(*photo)->load(fileOrigin(entity), LoadFromCloudOrLocal, true);
		} else if (auto document = std::get_if<not_null<DocumentData*>>(
				&entity.data)) {
			const auto &[i, ok] = documents.emplace(
				(*document)->createMediaView());
			(*i)->thumbnailWanted(fileOrigin(entity));
			if (!(*i)->canBePlayed()) {
				(*i)->automaticLoad(fileOrigin(entity), entity.item);
			}
		}
	}
	_preloadPhotos = std::move(photos);
	_preloadDocuments = std::move(documents);
}

Window::SessionController *OverlayWidget::findWindow(bool switchTo) const {
	const auto session = _session ? _session : _storiesSession;
	if (!session) {
		return nullptr;
	}

	const auto window = _openedFrom.get();
	if (window) {
		if (const auto controller = window->sessionController()) {
			if (&controller->session() == session) {
				return controller;
			}
		}
	}

	if (switchTo) {
		auto controllerPtr = (Window::SessionController*)nullptr;
		const auto account = not_null(&session->account());
		const auto sessionWindow = Core::App().windowFor(account);
		const auto anyWindow = (sessionWindow
			&& &sessionWindow->account() == account)
			? sessionWindow
			: window
			? window
			: sessionWindow;
		if (anyWindow) {
			anyWindow->invokeForSessionController(
				&session->account(),
				_history ? _history->peer.get() : nullptr,
				[&](not_null<Window::SessionController*> newController) {
					controllerPtr = newController;
				});
		}
		return controllerPtr;
	}

	return nullptr;
}

// #TODO unite and check
void OverlayWidget::clearBeforeHide() {
	_retireProtectedWindow = false;
	Ui::Tooltip::Hide();
	if (_dropdown) {
		_dropdown->hideMenu(true);
	}
	_closeByClickTimer.cancel();
	_verticalWheelDelta = 0;
	ExtrasState::disableGhostModeOnStoryClose(_storiesSession);
	_screenshotProtectionLifetime.destroy();
	checkSingleViewMediaBurn();
	_message = nullptr;
	_gallery = nullptr;
	_openFileOrigin = {};
	_sharedMedia = nullptr;
	_sharedMediaData = std::nullopt;
	_sharedMediaDataKey = std::nullopt;
	_userPhotos = nullptr;
	_userPhotosData = std::nullopt;
	_instantViewMedia = nullptr;
	_instantViewMediaData = std::nullopt;
	_collage = nullptr;
	_collageData = std::nullopt;
	clearStreaming();
	setStoriesPeer(nullptr);
	_layerBg->hideAll(anim::type::instant);
	assignMediaPointer(nullptr);
	_preloadPhotos.clear();
	_preloadDocuments.clear();
	if (_menu) {
		_menu->hideMenu(true);
	}
	_chapterText = QString();
	_chapterRect = QRect();
	_chapterAnimation.stop();
	_chapterTimer.cancel();
	_chapterArrows.clear();
	_speedBoostActive = false;
	_speedBoostFromMouse = false;
	_speedBoostAnimation.stop();
	_speedBoostHoldTimer.cancel();
	_speedBoostTicker.stop();
	_controlsHideTimer.cancel();
	_controlsState = ControlsShown;
	_controlsOpacity = anim::value(1);
	_helper->setControlsOpacity(1.);
	_groupThumbs = nullptr;
	_groupThumbsRect = QRect();
	_sponsoredButton = nullptr;
	_voteButton.destroy();
	_pollVotersWidget.destroy();
	_pollUpdateLifetime.destroy();
	_showRecognitionResults = false;
	_shownMedia = computeShownMedia();
}

void OverlayWidget::clearAfterHide() {
	_translation->clear();
	_backdrop = QImage();
	if (_viewerHost) {
		_viewerHost->setFullScreenBackdrop(false);
	}
	_backdropRefreshTimer.cancel();
	_fullScreenAnimation.stop();
	_showAnimation.stop();
	_showAnimationPending = false;
	_hidingAnimated = false;
	_widget->setAttribute(Qt::WA_TransparentForMouseEvents, false);
	_recognitionResult = {};
	_recognitionPendingSessionUniqueId = 0;
	_recognitionPendingPhotoId = 0;
	_recognitionPendingDocumentId = 0;
	_recognitionRetryOnLarge = false;
	clearRecognitionSelection();
	_ttlTooltip = nullptr;
	_ttlBadge = nullptr;
	_ttlBadgeItem = FullMsgId();
	_ttlBadgeDestroyAt = 0;
	_ttlDeferredClose = std::nullopt;
	++_displayGeneration;
	_ttlTimer.cancel();
	_body->hide();
	clearStreaming();
	destroyThemePreview();
	_radial.stop();
	_staticContent = QImage();
	_themePreview = nullptr;
	_voteButton.destroyDelayed();
	_pollVotersWidget.destroyDelayed();
	_themeApply.destroyDelayed();
	_themeCancel.destroyDelayed();
	_themeShare.destroyDelayed();
}

void OverlayWidget::receiveMouse() {
	_receiveMouse = true;
}

void OverlayWidget::findCurrent() {
	using namespace rpl::mappers;
	if (_gallery) {
		_fullIndex = _index;
		_fullCount = _gallery->media.size();
	} else if (_instantViewMediaData) {
		const auto key = instantViewMediaKey();
		const auto &items = *_instantViewMediaData;
		const auto i = key
			? ranges::find(items, *key)
			: end(items);
		_index = (i != end(items))
			? std::make_optional(int(i - begin(items)))
			: std::nullopt;
		_fullIndex = _index;
		_fullCount = items.size();
	} else if (_sharedMediaData) {
		_index = _message
			? _sharedMediaData->indexOf(_message->fullId())
			: _photo ? _sharedMediaData->indexOf(_photo) : std::nullopt;
		_fullIndex = _sharedMediaData->skippedBefore()
			? (_index | func::add(*_sharedMediaData->skippedBefore()))
			: std::nullopt;
		_fullCount = _sharedMediaData->fullCount();
	} else if (_userPhotosData) {
		_index = _photo ? _userPhotosData->indexOf(_photo->id) : std::nullopt;
		_fullIndex = _userPhotosData->skippedBefore()
			? (_index | func::add(*_userPhotosData->skippedBefore()))
			: std::nullopt;
		_fullCount = _userPhotosData->fullCount();
	} else if (_collageData) {
		const auto item = _videoCoverDocument
			? WebPageCollage::Item(_videoCoverDocument)
			: _photo ? WebPageCollage::Item(_photo) : _document;
		const auto &items = _collageData->items;
		const auto i = ranges::find(items, item);
		_index = (i != end(items))
			? std::make_optional(int(i - begin(items)))
			: std::nullopt;
		_fullIndex = _index;
		_fullCount = items.size();
	} else {
		_index = _fullIndex = _fullCount = std::nullopt;
	}
}

void OverlayWidget::updateHeader() {
	const auto channel = _peer ? _peer->asChannel() : nullptr;
	const auto media = _message ? _message->media() : nullptr;
	if (media && media->ttlSeconds()) {
		_headerText = _document
			? tr::lng_mediaview_disappearing_video(tr::now)
			: tr::lng_mediaview_disappearing_photo(tr::now);
	} else if (_document) {
		_headerText = _document->filename().isEmpty()
			? tr::lng_mediaview_doc_image(tr::now)
			: _document->filename();
	} else if (_message) {
		_headerText.clear();
	} else if (_user) {
		if (_photo && SyncUserFallbackPhotoViewer(_user) == _photo->id) {
			_headerText = tr::lng_mediaview_profile_public_photo(tr::now);
		} else if (_user->hasPersonalPhoto()
			&& _photo
			&& (_photo->id == _user->userpicPhotoId())) {
			_headerText = tr::lng_mediaview_profile_photo_by_you(tr::now);
		} else {
			_headerText = tr::lng_mediaview_profile_photo(tr::now);
		}
	} else if (channel && channel->isCommunity()) {
		_headerText = tr::lng_mediaview_community_photo(tr::now);
	} else if ((_history && _history->peer->isBroadcast())
		|| (channel && !channel->isMegagroup())) {
		_headerText = tr::lng_mediaview_channel_photo(tr::now);
	} else if (_peer) {
		_headerText = tr::lng_mediaview_group_photo(tr::now);
	} else {
		_headerText.clear();
	}
	_headerHasLink = !_headerText.isEmpty()
		&& computeOverviewType() != std::nullopt;
	if (_headerText.isEmpty()) {
		_headerNav = QRect();
		return;
	}
	auto hwidth = st::mediaviewThickFont->width(_headerText);
	if (hwidth > width() / 3) {
		hwidth = width() / 3;
		_headerText = st::mediaviewThickFont->elided(_headerText, hwidth, Qt::ElideMiddle);
	}
	_headerNav = QRect(st::mediaviewTextLeft, height() - st::mediaviewHeaderTop, hwidth, st::mediaviewThickFont->height);
}

} // namespace View
} // namespace Media
