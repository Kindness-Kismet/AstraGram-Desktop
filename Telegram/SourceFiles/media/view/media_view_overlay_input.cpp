/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_widget_internal.h"

#include "apiwrap.h"
#include "api/api_attached_stickers.h"
#include "api/api_peer_photo.h"
#include "api/api_polls.h"
#include "base/platform/base_platform_haptic.h"
#include "base/platform/base_platform_info.h"
#include "base/qt/qt_common_adapters.h"
#include "base/timer_rpl.h"
#include "base/unixtime.h"
#include "boxes/report_messages_box.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/core_screenshot_protection.h"
#include "core/shortcuts.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_document_media.h"
#include "data/data_file_click_handler.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "extras/extras_settings.h"
#include "extras/features/media_viewer/viewer_host.h"
#include "extras/features/media_viewer/viewer_layout.h"
#include "extras/features/video_cover/video_cover.h"
#include "extras/ui/context_menu/downloaded_file_menu.h"
#include "history/history.h"
#include "history/history_item_helpers.h"
#include "history/view/media/history_view_media.h"
#include "history/view/reactions/history_view_reactions_selector.h"
#include "info/info_memento.h"
#include "info/statistics/info_statistics_widget.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/player/media_player_instance.h"
#include "media/stories/media_stories_post.h"
#include "media/stories/media_stories_share.h"
#include "media/stories/media_stories_view.h"
#include "media/streaming/media_streaming_player.h"
#include "media/view/media_view_group_thumbs.h"
#include "menu/menu_sponsored.h"
#include "platform/platform_overlay_widget.h"
#include "styles/style_extras_styles.h"
#include "styles/style_menu_icons.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/swipe_handler_data.h"
#include "ui/layers/layer_manager.h"
#include "ui/text/format_values.h"
#include "ui/text/text_utilities.h"
#include "ui/ui_utility.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtGui/QNativeGestureEvent>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>

namespace Media {
namespace View {
namespace {

constexpr auto kMaxZoomLevel = 7; // x8
constexpr auto kPinchZoomStep = 0.25;
constexpr auto kSeekTimeMs = 5 * crl::time(1000);
constexpr auto kSeekTimeMsLong = 10 * crl::time(1000);
// 越界拖动的阻尼系数与松手回弹时长。
constexpr auto kDragOvershootFactor = 0.55;
constexpr auto kDragReturnDuration = crl::time(240);

// 越界位移随拖动距离递减增长，始终小于可见区域的尺寸 size。
[[nodiscard]] float64 DragOvershoot(float64 distance, float64 size) {
	const auto value = std::abs(distance) * kDragOvershootFactor;
	return std::copysign(value / (value / size + 1.), distance);
}

// DragOvershoot 的反函数：由显示偏移换算回拖动距离。
[[nodiscard]] float64 DragOvershootDistance(float64 shown, float64 size) {
	const auto value = std::min(std::abs(shown), size - 1.);
	return std::copysign(
		value / (kDragOvershootFactor * (1. - value / size)),
		shown);
}

[[nodiscard]] int LayoutIndependentKey(not_null<QKeyEvent*> e) {
	if constexpr (Platform::IsWindows()) {
		const auto native = int(e->nativeVirtualKey());
		if (native >= Qt::Key_A && native <= Qt::Key_Z) {
			return native;
		}
	}
	return e->key();
}

} // namespace

void OverlayWidget::fillContextMenuActions(
		const Ui::Menu::MenuCallback &addAction,
		std::optional<QPoint> position) {
	if (_gallery && _index) {
		const auto item = _gallery->media[*_index];
		const auto invoke = [=](Fn<void(GalleryMedia)> action) {
			return [=] {
				close();
				action(item);
			};
		};
		if (_gallery->edit) {
			addAction(
				tr::lng_context_edit_msg(tr::now),
				invoke(_gallery->edit),
				&st::mediaMenuIconEdit);
		}
		if (_gallery->remove) {
			addAction(
				tr::lng_context_delete_msg(tr::now),
				invoke(_gallery->remove),
				&st::mediaMenuIconDelete);
		}
		if (_gallery->setCover && _document && _streamed) {
			const auto &video = _streamed->instance.info().video;
			const auto position = video.state.position;
			if (position != kTimeUnknown) {
				const auto set = _gallery->setCover;
				const auto document = not_null(_document);
				const auto use = [=] {
					close();
					set(document, position);
				};
				addAction(
					tr::lng_bot_media_previews_use_cover(
						tr::now),
					use,
					&st::mediaMenuIconEdit);
			}
		}
	}
	if (_message && _message->isSponsored()) {
		if (const auto window = findWindow()) {
			const auto show = window->uiShow();
			const auto fullId = _message->fullId();
			Menu::FillSponsored(
				addAction,
				show,
				fullId,
				{ .dark = true, .skipInfo = true });
		}
		return;
	}
	if (_message) {
		const auto media = _message->media();
		const auto invoice = media ? media->invoice() : nullptr;
		if (invoice
			&& invoice->isPaidMedia
			&& invoice->currency == Ui::kCreditsCurrency
			&& !invoice->extendedMedia.empty()
			&& invoice->amount > 0) {
			addAction(
				Lang::FormatCountDecimal(invoice->amount),
				[] {},
				&st::menuIconStar);
		}
	}
	const auto story = _stories ? _stories->story() : nullptr;
	if (!story && _document && _document->loading()) {
		addAction(
			tr::lng_cancel(tr::now),
			[=] { saveCancel(); },
			&st::menuIconCancel);
	}
	if (_message && _message->isRegular()) {
		addAction(
			tr::lng_context_to_msg(tr::now),
			[=] { toMessage(); },
			&st::menuIconShowInChat);
	}
	if (_message && _document && ExtrasVideoCover::hasCover(_message, _document)) {
		const auto itemId = _message->fullId();
		const auto document = _document;
		addAction(tr::extras_ContextVideoCover(tr::now), [=] {
			const auto controller = findWindow();
			const auto item = document->owner().message(itemId);
			if (!controller || !item) {
				return;
			}
			ExtrasVideoCover::showCover(controller, item, document);
		}, &st::menuIconPhoto);
	}
	if (_message && _videoCoverDocument) {
		const auto itemId = _message->fullId();
		const auto document = _videoCoverDocument;
		addAction(tr::extras_ContextReturnVideo(tr::now), [=] {
			const auto controller = findWindow();
			const auto item = document->owner().message(itemId);
			if (!controller || !item) {
				return;
			}
			controller->openDocument(document, true, {
				.id = itemId,
				.topicRootId = item->topicRootId(),
				.monoforumPeerId = item->sublistPeerId(),
			});
		}, &st::menuIconRestore);
	}
	if (currentPollAnswer()) {
		const auto media = _message ? _message->media() : nullptr;
		const auto poll = media ? media->poll() : nullptr;
		if (poll
			&& poll->voted()
			&& !poll->closed()
			&& !poll->quiz()
			&& !poll->revotingDisabled()) {
			const auto itemId = _message->fullId();
			addAction(tr::lng_polls_retract(tr::now), [=] {
				if (_session) {
					_session->api().polls().sendVotes(itemId, {});
				}
			}, &st::menuIconRetractVote);
		}
	}
	if (story && story->peer()->isSelf()) {
		const auto inProfile = story->inProfile();
		const auto text = inProfile
			? tr::lng_mediaview_archive_story(tr::now)
			: tr::lng_mediaview_save_to_profile(tr::now);
		addAction(text, [=] {
			if (_stories) {
				_stories->toggleInProfileRequested(!inProfile);
			}
		}, (inProfile
			? &st::menuIconStoriesArchive
			: &st::menuIconStoriesSave));
	}
	if ((!story || story->canDownloadChecked())
		&& _document
		&& !_document->filepath(true).isEmpty()
		&& !(_message && _message->forbidsSaving())) {
		const auto text = Platform::IsMac()
			? tr::lng_context_show_in_finder(tr::now)
			: tr::lng_context_show_in_folder(tr::now);
		addAction(
			text,
			[=] { showInFolder(); },
			&st::menuIconShowInFolder);
	}
	if (_document) {
		if (const auto controller = findWindow()) {
			ExtrasUi::addDeleteDownloadedFileAction(addAction, controller, _document);
		}
	}
	if (_session && !_stories && !_recognitionResult.items.empty()) {
		auto spans = _recognition.spans();
		const auto selected = !spans.empty();
		if (position && !activeRecognition().hasSelection()) {
			const auto hit = [&](const RecognitionSelection &selection) {
				return selection.positionAt(
					*position,
					finalContentRect(),
					_rotation,
					false);
			};
			const auto translated = _translation->result().success
				&& hit(_translation->selection()).item >= 0;
			const auto at = translated
				? RecognitionPosition()
				: hit(_recognition);
			if (at.item >= 0) {
				const auto &text = _recognitionResult.items[at.item].text;
				spans.push_back({ at.item, 0, int(text.size()) });
			}
		}
		if (!spans.empty() || !_translation->active()) {
			addAction(
				selected
					? tr::lng_context_translate_selected(tr::now)
					: tr::lng_context_translate(tr::now),
				[=] { translateRecognition(spans); },
				&st::mediaMenuIconTranslate);
		}
		if (_translation->active()) {
			addAction(
				tr::lng_translate_show_original(tr::now),
				[=] {
					_translation->clear();
					update();
				},
				&st::mediaMenuIconTranslate);
		}
	}
	const auto hasRecognitionSelection = activeRecognition().hasSelection();
	if (hasRecognitionSelection) {
		addAction(
			tr::lng_context_copy_selected(tr::now),
			[=] { copyRecognitionSelection(); },
			&st::menuIconCopy);
	}
	if (!hasRecognitionSelection && !hasCopyMediaRestriction()) {
		if ((_document && documentContentShown()) || (_photo && _photoMedia->loaded())) {
			addAction(
				((_document && _streamed)
					? tr::lng_mediaview_copy_frame(tr::now)
					: tr::lng_mediaview_copy(tr::now)),
				[=] { copyMedia(); },
				&st::menuIconCopy);
		}
	}
	if ((_photo && _photo->hasAttachedStickers())
		|| (_document && _document->hasAttachedStickers())) {
		addAction(
			tr::lng_context_attached_stickers(tr::now),
			[=] { showAttachedStickers(); },
			&st::menuIconStickers);
	}
	if (_message && _message->allowsForward()) {
		addAction(
			tr::lng_mediaview_forward(tr::now),
			[=] { forwardMedia(); },
			&st::menuIconForward);
		if (canShareAtTime()) {
			const auto now = [=] {
				return tr::lng_mediaview_share_at_time(
					tr::now,
					lt_time,
					Stories::FormatShareAtTime(shareAtVideoTimestamp()));
			};
			const auto action = addAction(
				now(),
				[=] { shareAtTime(); },
				&st::menuIconShare);
			struct State {
				rpl::variable<QString> text;
				rpl::lifetime lifetime;
			};
			const auto state = Ui::CreateChild<State>(action);
			state->text = rpl::single(
				rpl::empty
			) | rpl::then(
				base::timer_each(120)
			) | rpl::map(now);
			state->text.changes() | rpl::on_next([=](QString value) {
				action->setText(value);
			}, state->lifetime);
		}
	}
	if (story && story->canShare()) {
		addAction(tr::lng_mediaview_forward(tr::now), [=] {
			_stories->shareRequested();
		}, &st::menuIconForward);
	}
	if (story && Stories::CanEditStory(story)) {
		const auto id = story->fullId();
		addAction(tr::lng_story_edit(tr::now), [=] {
			const auto window = findWindow();
			if (!window || !_session) {
				return;
			}
			const auto &stories = _session->data().stories();
			if (const auto found = stories.lookup(id)) {
				close();
				Stories::EditStory(window, *found);
			}
		}, &st::mediaMenuIconEdit);
	}
	if (story && Stories::CanEditStoryPrivacy(story)) {
		const auto id = story->fullId();
		addAction(tr::lng_story_edit_privacy(tr::now), [=] {
			if (!_session) {
				return;
			}
			const auto &stories = _session->data().stories();
			if (const auto found = stories.lookup(id)) {
				Stories::EditStoryPrivacy(uiShow(), *found);
			}
		}, &st::mediaMenuIconPrivacy);
	}
	if (story && Stories::CanRepostStory(story)) {
		const auto id = story->fullId();
		addAction(tr::lng_story_repost(tr::now), [=] {
			const auto window = findWindow();
			if (!window || !_session) {
				return;
			}
			const auto &stories = _session->data().stories();
			if (const auto found = stories.lookup(id)) {
				close();
				Stories::RepostStory(window, *found);
			}
		}, &st::mediaMenuIconForward);
	}
	const auto canDelete = [&] {
		if (story && story->canDelete()) {
			return true;
		} else if (_message && _message->canDelete()) {
			return true;
		} else if (!_message
			&& _photo
			&& _user
			&& _user == _user->session().user()) {
			return _userPhotosData && _fullIndex && _fullCount;
		} else if (_photo && _photo->peer && _photo->peer->userpicPhotoId() == _photo->id) {
			if (auto chat = _photo->peer->asChat()) {
				return chat->canEditInformation();
			} else if (auto channel = _photo->peer->asChannel()) {
				return channel->canEditInformation();
			}
		}
		return false;
	}();
	if (canDelete) {
		addAction(
			tr::lng_mediaview_delete(tr::now),
			[=] { deleteMedia(); },
			&st::menuIconDelete);
	}
	if (!hasCopyMediaRestriction(true)) {
		addAction(
			tr::lng_mediaview_save_as(tr::now),
			[=] { saveAs(); },
			(saveControlLocked()
				? &st::extrasMenuIconDownloadLocked
				: &st::menuIconDownload));
	}

	if (const auto overviewType = computeOverviewType()) {
		const auto text = (_document || _videoCoverDocument)
			? tr::lng_mediaview_files_all(tr::now)
			: tr::lng_mediaview_photos_all(tr::now);
		addAction(
			text,
			[=] { showMediaOverview(); },
			&st::menuIconShowAll);
	}
	[&] { // Set userpic.
		if (!_peer || !_photo || (_peer->userpicPhotoId() == _photo->id)) {
			return;
		}
		using Type = SharedMediaType;
		if (sharedMediaType().value_or(Type::File) == Type::ChatPhoto) {
			if (const auto chat = _peer->asChat()) {
				if (!chat->canEditInformation()) {
					return;
				}
			} else if (const auto channel = _peer->asChannel()) {
				if (!channel->canEditInformation()) {
					return;
				}
			} else {
				return;
			}
		} else if (userPhotosKey()) {
			if (_user != _user->session().user()) {
				return;
			}
		} else {
			return;
		}
		const auto photo = _photo;
		const auto peer = _peer;
		addAction(tr::lng_mediaview_set_userpic(tr::now), [=] {
			auto lifetime = std::make_shared<rpl::lifetime>();
			peer->session().changes().peerFlagsValue(
				peer,
				Data::PeerUpdate::Flag::Photo
			) | rpl::on_next([=]() mutable {
				if (lifetime) {
					base::take(lifetime)->destroy();
				}
				close();
			}, *lifetime);

			peer->session().api().peerPhoto().set(peer, photo);
		}, &st::menuIconProfile);
	}();
	[&] { // Report userpic.
		if (!_peer || !_photo) {
			return;
		}
		using Type = SharedMediaType;
		if (userPhotosKey()) {
			if (_peer->isSelf() || _peer->isNotificationsUser()) {
				return;
			} else if (const auto user = _peer->asUser()) {
				if (user->hasPersonalPhoto()
					&& user->userpicPhotoId() == _photo->id) {
					return;
				}
			}
		} else if ((sharedMediaType().value_or(Type::File) == Type::ChatPhoto)
			|| (_peer->userpicPhotoId() == _photo->id)) {
			if (const auto chat = _peer->asChat()) {
				if (chat->canEditInformation()) {
					return;
				}
			} else if (const auto channel = _peer->asChannel()) {
				if (channel->canEditInformation()) {
					return;
				}
			} else {
				return;
			}
		} else {
			return;
		}
		const auto photo = _photo;
		const auto peer = _peer;
		addAction(tr::lng_mediaview_report_profile_photo(tr::now), [=] {
			if (const auto window = findWindow()) {
				close();
				window->show(
					ReportProfilePhotoBox(peer, photo),
					Ui::LayerOption::CloseOther);
			}
		}, &st::menuIconReport);
	}();
	{
		const auto channel = story ? story->peer()->asChannel() : nullptr;
		using Flag = ChannelDataFlag;
		if (channel && (channel->flags() & Flag::CanGetStatistics)) {
			const auto peer = channel;
			const auto fullId = story->fullId();
			addAction(tr::lng_stats_title(tr::now), [=] {
				if (const auto window = findWindow()) {
					close();
					using namespace Info;
					window->showSection(Statistics::Make(peer, {}, fullId));
				}
			}, &st::menuIconStats);
		}
	}
	if (_stories
		&& _stories->allowStealthMode()
		&& story
		&& story->peer()->isUser()
		&& !story->call()) {
		const auto now = base::unixtime::now();
		const auto stealth = _session->data().stories().stealthMode();
		addAction(tr::lng_stealth_mode_menu_item(tr::now), [=] {
			_stories->setupStealthMode();
		}, ((_session->premium() || (stealth.enabledTill > now))
			? &st::menuIconStealth
			: &st::menuIconStealthLocked));
	}
	if (story && story->canReport()) {
		addAction(tr::lng_profile_report(tr::now), [=] {
			_stories->reportRequested();
		}, &st::menuIconReport);
	}
}

auto OverlayWidget::computeOverviewType() const
-> std::optional<SharedMediaType> {
	if (_instantViewMediaData) {
		return std::nullopt;
	}
	if (const auto mediaType = sharedMediaType()) {
		if (const auto overviewType = SharedMediaOverviewType(*mediaType)) {
			return overviewType;
		} else if (mediaType == SharedMediaType::PhotoVideo) {
			if (_videoCoverDocument) {
				return SharedMediaOverviewType(SharedMediaType::Video);
			} else if (_photo) {
				return SharedMediaOverviewType(SharedMediaType::Photo);
			} else if (_document) {
				return SharedMediaOverviewType(SharedMediaType::Video);
			}
		}
	}
	return std::nullopt;
}

void OverlayWidget::zoomIn(std::optional<QPoint> anchor) {
	auto newZoom = _zoom;
	const auto full = _fullScreenVideo ? _zoomToScreen : _zoomToDefault;
	if (newZoom == kZoomToScreenLevel) {
		if (int(std::ceil(full)) <= kMaxZoomLevel) {
			newZoom = int(std::ceil(full));
		}
	} else {
		if (newZoom < full && (newZoom + 1 > full || (full > kMaxZoomLevel && newZoom == kMaxZoomLevel))) {
			newZoom = kZoomToScreenLevel;
		} else if (newZoom < kMaxZoomLevel) {
			++newZoom;
		}
	}
	zoomUpdate(newZoom, anchor);
}

void OverlayWidget::zoomOut(std::optional<QPoint> anchor) {
	auto newZoom = _zoom;
	const auto full = _fullScreenVideo ? _zoomToScreen : _zoomToDefault;
	if (newZoom == kZoomToScreenLevel) {
		if (int(std::floor(full)) >= -kMaxZoomLevel) {
			newZoom = int(std::floor(full));
		}
	} else {
		if (newZoom > full && (newZoom - 1 < full || (full < -kMaxZoomLevel && newZoom == -kMaxZoomLevel))) {
			newZoom = kZoomToScreenLevel;
		} else if (newZoom > -kMaxZoomLevel) {
			--newZoom;
		}
	}
	zoomUpdate(newZoom, anchor);
}

void OverlayWidget::zoomReset() {
	if (_stories || _fullScreenVideo) {
		return;
	}
	auto newZoom = _zoom;
	const auto full = _fullScreenVideo ? _zoomToScreen : _zoomToDefault;
	if (_zoom == 0) {
		if (int(std::floor(full)) == int(std::ceil(full))
			&& int(base::SafeRound(full)) >= -kMaxZoomLevel
			&& int(base::SafeRound(full)) <= kMaxZoomLevel) {
			newZoom = int(base::SafeRound(full));
		} else {
			newZoom = kZoomToScreenLevel;
		}
	} else {
		newZoom = 0;
	}
	_x = -_width / 2;
	_y = _skipTop - (_height / 2);
	float64 z = (_zoom == kZoomToScreenLevel) ? full : _zoom;
	if (z >= 0) {
		_x = int(base::SafeRound(_x * (z + 1)));
		_y = int(base::SafeRound(_y * (z + 1)));
	} else {
		_x = int(base::SafeRound(_x / (-z + 1)));
		_y = int(base::SafeRound(_y / (-z + 1)));
	}
	_x += width() / 2;
	_y += _availableHeight / 2;
	update();
	zoomUpdate(newZoom);
}

void OverlayWidget::zoomUpdate(
		int32 &newZoom,
		std::optional<QPoint> anchor) {
	if (newZoom != kZoomToScreenLevel) {
		while ((newZoom < 0 && (-newZoom + 1) > _w) || (-newZoom + 1) > _h) {
			++newZoom;
		}
	}
	setZoomLevel(newZoom, false, anchor);
}

void OverlayWidget::toggleZoomAt(QPoint position) {
	// 能完整放下的图默认按原始大小显示，放不下的缩小到适应窗口。
	const auto fit = (_zoomToDefault >= 0.) ? 0 : kZoomToScreenLevel;
	if (_zoom != fit) {
		auto newZoom = fit;
		zoomUpdate(newZoom);
		return;
	}
	// 缩得较小的大图放到原始大小，其余放大到两倍。
	auto newZoom = (fit == kZoomToScreenLevel && _zoomToDefault <= -0.5)
		? 0
		: 1;
	zoomUpdate(newZoom, position);
}

bool OverlayWidget::zoomsByDoubleClickAt(QPoint position) const {
	return !_stories
		&& !_fullScreenVideo
		&& contentShown()
		&& finalContentRect().contains(position);
}

void OverlayWidget::handleKeyPress(not_null<QKeyEvent*> e) {
	if (_processingKeyPress) {
		return;
	}
	_processingKeyPress = true;
	const auto guard = gsl::finally([&] { _processingKeyPress = false; });
	// Ctrl + S is claimed against other shortcuts in eventFilter().
	if (e == QKeySequence::Save || e == QKeySequence::SaveAs) {
		saveAs();
		return;
	}
	const auto key = LayoutIndependentKey(e);
	const auto modifiers = e->modifiers();
	const auto ctrl = modifiers.testFlag(Qt::ControlModifier);
	if (_stories) {
		if (key == Qt::Key_Space && _down != Over::Video) {
			_stories->togglePaused(!_stories->paused());
			return;
		}
	} else if (_streamed) {
		// Ctrl + F for full screen toggle is in eventFilter().
		const auto toggleFull = (modifiers.testFlag(Qt::AltModifier) || ctrl)
			&& (key == Qt::Key_Enter || key == Qt::Key_Return);
		if (toggleFull) {
			playbackToggleFullScreen();
			return;
		} else if (key == Qt::Key_K) {
			playbackPauseResume();
			return;
		} else if (key == Qt::Key_Space) {
			if (!e->isAutoRepeat()) {
				_speedBoostHoldTimer.callOnce(
					st::mediaviewSpeedBoostHoldDelay);
			}
			return;
		} else if (key == Qt::Key_J) {
			activateControls();
			seekRelativeTime(-kSeekTimeMsLong);
			return;
		} else if (key == Qt::Key_L) {
			activateControls();
			seekRelativeTime(kSeekTimeMsLong);
			return;
		} else if ((key == Qt::Key_Period || key == Qt::Key_Comma)
			&& _streamed->instance.player().paused()) {
			if (e->isAutoRepeat()
				&& (_frameStepThrottle.isActive()
					|| _frameStepPending
					|| !_streamed->instance.player().ready())) {
				return;
			}
			activateControls();
			_frameStepPending = (key == Qt::Key_Period)
				? Streaming::FrameSeek::Forward
				: Streaming::FrameSeek::Backward;
			flushPendingFrameStep();
			return;
		} else if (modifiers.testFlag(Qt::AltModifier)
			&& (key == Qt::Key_Left || key == Qt::Key_Right)
			&& _streamed->controls
			&& _streamed->controls->hasTimestamps()) {
			const auto &state = _streamed->instance.info().video.state;
			const auto duration = state.duration;
			if (duration > 0) {
				const auto progress = state.position
					/ float64(duration);
				const auto &controls = _streamed->controls;
				if (key == Qt::Key_Right) {
					if (const auto ts = controls->nextTimestamp(progress)) {
						activateControls();
						restartAtProgress(ts->position);
						showChapterIndicator(ts->label, 1);
					}
				} else {
					if (const auto ts = controls->prevTimestamp(progress)) {
						activateControls();
						restartAtProgress(ts->position);
						showChapterIndicator(ts->label, -1);
					} else {
						activateControls();
						restartAtSeekPosition(0);
					}
				}
			}
			return;
		} else if (_fullScreenVideo) {
			if (key == Qt::Key_Escape) {
				playbackToggleFullScreen();
			} else if (ctrl) {
			} else if (key == Qt::Key_0) {
				activateControls();
				restartAtSeekPosition(0);
			} else if (key >= Qt::Key_1 && key <= Qt::Key_9) {
				activateControls();
				const auto index = int(key - Qt::Key_0);
				restartAtProgress(index / 10.0);
			} else if (key == Qt::Key_Left) {
				activateControls();
				seekRelativeTime(-kSeekTimeMs);
			} else if (key == Qt::Key_Right) {
				activateControls();
				seekRelativeTime(kSeekTimeMs);
			}
			return;
		}
	}
	if (!_menu && key == Qt::Key_Escape && _viewerHost && _fullscreen) {
		// 窗口内模式先退出全屏，再按一次才关闭。
		toggleFullScreen(false);
		return;
	}
	if (!_menu && key == Qt::Key_Escape) {
		if (_document && _document->loading() && !_streamed) {
			handleDocumentClick();
		} else {
			close();
		}
	} else if (key == Qt::Key_Copy || (key == Qt::Key_C && ctrl)) {
		if (!copyRecognitionSelection()) {
			copyMedia();
		}
	} else if (key == Qt::Key_Enter
		|| key == Qt::Key_Return
		|| key == Qt::Key_Space) {
		if (_streamed) {
			playbackPauseResume();
		} else if (_document
			&& !_document->loading()
			&& (documentBubbleShown() || !_documentMedia->loaded())) {
			handleDocumentClick();
		}
	} else if (key == Qt::Key_Left) {
		if (_controlsHideTimer.isActive()) {
			activateControls();
		}
		moveToNext(-1);
	} else if (key == Qt::Key_H && !_stories) {
		if (_flip & Qt::Horizontal) {
			_flip &= ~Qt::Horizontal;
		} else {
			_flip |= Qt::Horizontal;
		}
		if (_photo) {
			validatePhotoCurrentImage();
			redisplayContent();
		}
	} else if (key == Qt::Key_V && !_stories) {
		if (_flip & Qt::Vertical) {
			_flip &= ~Qt::Vertical;
		} else {
			_flip |= Qt::Vertical;
		}
		if (_photo) {
			validatePhotoCurrentImage();
			redisplayContent();
		}
	} else if (key == Qt::Key_Right) {
		if (_controlsHideTimer.isActive()) {
			activateControls();
		}
		if (!moveToNext(1) && _stories) {
			storiesClose();
		}
	} else if (ctrl) {
		if (key == Qt::Key_Plus
			|| key == Qt::Key_Equal
			|| key == Qt::Key_Asterisk
			|| key == ']') {
			zoomIn();
		} else if (key == Qt::Key_Minus || key == Qt::Key_Underscore) {
			zoomOut();
		}
	} else if (_stories) {
		_stories->tryProcessKeyInput(e);
	}
}

void OverlayWidget::handleKeyRelease(not_null<QKeyEvent*> e) {
	if (e->isAutoRepeat()) {
		return;
	}
	if (e->key() == Qt::Key_Space && _streamed && !_stories) {
		if (_speedBoostHoldTimer.isActive()) {
			_speedBoostHoldTimer.cancel();
			playbackPauseResume();
		} else if (_speedBoostActive) {
			stopSpeedBoost();
		}
	}
}

void OverlayWidget::handleWheelEvent(not_null<QWheelEvent*> e) {
	constexpr auto step = int(QWheelEvent::DefaultDeltasPerStep);

	const auto phase = e->phase();
	if (phase == Qt::ScrollBegin) {
		_verticalWheelDelta = 0;
	}
	const auto angle = e->angleDelta();
	if (_swipeNavigating || std::abs(angle.x()) > std::abs(angle.y())) {
		_verticalWheelDelta = 0;
		return;
	}
	const auto acceptForJump = !_stories
		&& ((e->source() == Qt::MouseEventNotSynthesized)
			|| (e->source() == Qt::MouseEventSynthesizedBySystem));
	const auto ctrl = e->modifiers().testFlag(Qt::ControlModifier);
	const auto swap = !_stories
		&& (_photo || (_document
			&& (_document->isImage() || _document->isVideoFile())))
		&& ExtrasSettings::getInstance().mediaViewerWheelZoom();
	const auto zoom = (ctrl != swap);
	if (!acceptForJump && !(ctrl && zoom)) {
		_verticalWheelDelta = 0;
		return;
	}
	if (_verticalWheelZoom != zoom) {
		_verticalWheelZoom = zoom;
		_verticalWheelDelta = 0;
	}
	const auto anchor = zoomAnchor(e->globalPosition());
	_verticalWheelDelta += angle.y();
	while (std::abs(_verticalWheelDelta) >= step) {
		const auto direction = (_verticalWheelDelta > 0) ? 1 : -1;
		_verticalWheelDelta -= direction * step;
		if (!zoom) {
			moveToNext(-direction);
		} else if (direction > 0) {
			zoomIn(anchor);
		} else {
			zoomOut(anchor);
		}
	}
	if (phase == Qt::ScrollEnd) {
		_verticalWheelDelta = 0;
	}
}

void OverlayWidget::setupSwipeNavigation() {
	struct State {
		Ui::Controls::SwipeBackResult back;
		bool mirrored = false;
	};
	const auto state = lifetime().make_state<State>();
	const auto colors = []() -> std::pair<QColor, QColor> {
		return {
			st::mediaviewControlBg->c,
			st::mediaviewControlFg->c,
		};
	};
	auto update = [=](Ui::Controls::SwipeContextData data) {
		_swipeNavigating = (data.translation != 0);
		if (data.translation != 0) {
			const auto mirrored = (data.translation < 0);
			if (!state->back.callback || state->mirrored != mirrored) {
				state->back = Ui::Controls::SetupSwipeBack(
					_body,
					colors,
					mirrored,
					false,
					[=] { return _minUsedTop + _maxUsedHeight / 2; });
				state->mirrored = mirrored;
			}
			state->back.callback(data);
		} else if (state->back.lifetime) {
			state->back = {};
		}
	};
	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		if (_stories) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		const auto next = (data.direction == Qt::LeftToRight);
		if (next ? !_rightNavVisible : !_leftNavVisible) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
			moveToNext(next ? 1 : -1);
		});
	};
	Ui::Controls::SetupSwipeHandler({
		.widget = _body,
		.update = std::move(update),
		.init = std::move(init),
	});
}

bool OverlayWidget::handleNativeGesture(not_null<QNativeGestureEvent*> e) {
	if (e->gestureType() == Qt::BeginNativeGesture) {
		_pinchZoomAccumulated = 0.;
		_zoomAtLimit = false;
		return false;
	} else if (e->gestureType() != Qt::ZoomNativeGesture) {
		return false;
	} else if (_stories || _fullScreenVideo) {
		return false;
	}
	const auto stepZoom = [&](auto &&zoom) {
		const auto before = _zoom;
		zoom();
		if (_zoom != before) {
			_zoomAtLimit = false;
		} else if (!_zoomAtLimit) {
			_zoomAtLimit = true;
			base::Platform::Haptic();
		}
	};
	const auto anchor = zoomAnchor(e->globalPos());
	_pinchZoomAccumulated += e->value();
	while (_pinchZoomAccumulated >= kPinchZoomStep) {
		_pinchZoomAccumulated -= kPinchZoomStep;
		stepZoom([&] { zoomIn(anchor); });
	}
	while (_pinchZoomAccumulated <= -kPinchZoomStep) {
		_pinchZoomAccumulated += kPinchZoomStep;
		stepZoom([&] { zoomOut(anchor); });
	}
	return true;
}

QPoint OverlayWidget::zoomAnchor(QPointF globalPosition) const {
	return _widget->mapFromGlobal(globalPosition.toPoint());
}

void OverlayWidget::setZoomLevel(
		int newZoom,
		bool force,
		std::optional<QPoint> anchor) {
	if (_stories
		|| (!force && _zoom == newZoom)
		|| (_fullScreenVideo && newZoom != kZoomToScreenLevel)) {
		return;
	}

	const auto full = _fullScreenVideo ? _zoomToScreen : _zoomToDefault;
	float64 nx, ny, z = (_zoom == kZoomToScreenLevel) ? full : _zoom;
	const auto contentSize = videoShown()
		? style::ConvertScale(videoSize())
		: QSize(_width, _height);
	const auto anchorX = anchor ? float64(anchor->x()) : (width() / 2.);
	const auto anchorY = anchor
		? float64(anchor->y())
		: (_availableHeight / 2.);
	_oldGeometry = contentGeometry();
	_geometryAnimation.stop();

	_w = contentSize.width();
	_h = contentSize.height();
	if (z >= 0) {
		nx = (_x - anchorX) / (z + 1);
		ny = (_y - anchorY) / (z + 1);
	} else {
		nx = (_x - anchorX) * (-z + 1);
		ny = (_y - anchorY) * (-z + 1);
	}
	_zoom = newZoom;
	z = (_zoom == kZoomToScreenLevel) ? full : _zoom;
	if (z > 0) {
		_w = int(base::SafeRound(_w * (z + 1)));
		_h = int(base::SafeRound(_h * (z + 1)));
		_x = int(base::SafeRound(nx * (z + 1) + anchorX));
		_y = int(base::SafeRound(ny * (z + 1) + anchorY));
	} else {
		_w = int(base::SafeRound(_w / (-z + 1)));
		_h = int(base::SafeRound(_h / (-z + 1)));
		_x = int(base::SafeRound(nx / (-z + 1) + anchorX));
		_y = int(base::SafeRound(ny / (-z + 1) + anchorY));
	}
	snapXY();
	if (_opengl) {
		_geometryAnimation.start(
			[=] { update(); },
			0.,
			1.,
			st::widgetFadeDuration/*,
			anim::easeOutCirc*/);
	}
	update();
}

void OverlayWidget::handleMousePress(
		QPoint position,
		Qt::MouseButton button) {
	updateOver(position);
	_closeByClickTimer.cancel();
	if (_menu || !_receiveMouse) {
		return;
	}

	ClickHandler::pressed();

	if (button == Qt::LeftButton) {
		_down = Over::None;
		if (!ClickHandler::getPressed()) {
			if ((_over == Over::Left && moveToNext(-1))
				|| (_over == Over::Right && moveToNext(1))
				|| (_stories
					&& _over == Over::LeftStories
					&& _stories->jumpFor(-1))
				|| (_stories
					&& _over == Over::RightStories
					&& _stories->jumpFor(1))) {
				_lastAction = position;
			} else if (_over == Over::Name
				|| _over == Over::Date
				|| _over == Over::Header
				|| _over == Over::Save
				|| _over == Over::Share
				|| _over == Over::Rotate
				|| _over == Over::Draw
				|| _over == Over::Recognize
				|| _over == Over::Icon
				|| _over == Over::More
				|| _over == Over::FullScreen
				|| _over == Over::Close
				|| _over == Over::Video) {
				_down = _over;
				if (_over == Over::Video && _stories) {
					_stories->contentPressed(true);
				} else if (_over == Over::Video
					&& _streamed
					&& !_stories) {
					_speedBoostFromMouse = true;
					_speedBoostDragAccum = position.x();
					_speedBoostHoldTimer.callOnce(
						st::mediaviewSpeedBoostHoldDelay);
				}
			} else if (const auto at = recognitionPositionAt(position)
				; at.item >= 0) {
				activeRecognition().start(at);
				_translation->invalidateImage();
				_mStart = position;
				update();
			} else if (!_saveMsg.contains(position) || !isSaveMsgShown()) {
				_pressed = true;
				_dragging = 0;
				updateCursor();
				_mStart = position;
				_xStart = _x;
				_yStart = _y;
			}
		}
	} else if (button == Qt::MiddleButton) {
		zoomReset();
	}
	activateControls();
}

bool OverlayWidget::startHostMove() {
	// 灯箱样式下按住顶部栏拖动，移动承载查看器的窗口。
	if (!lightboxStyle()
		|| _fullscreen
		|| (_mStart.y() >= _minUsedTop
			+ ExtrasFeatures::MediaViewer::topBarHeight())) {
		return false;
	}
	_pressed = false;
	_dragging = 0;
	if (_embeddedHost) {
		_embeddedHost->startMove();
	} else {
		_viewerHost->startMove();
	}
	return true;
}

bool OverlayWidget::handleDoubleClick(
		QPoint position,
		Qt::MouseButton button) {
	updateOver(position);

	if (button == Qt::LeftButton
		&& _over == Over::None
		&& zoomsByDoubleClickAt(position)) {
		_closeByClickTimer.cancel();
		toggleZoomAt(position);
		return true;
	}
	if (_over != Over::Video || button != Qt::LeftButton) {
		return false;
	}
	_speedBoostHoldTimer.cancel();
	_speedBoostFromMouse = false;
	if (_speedBoostActive) {
		stopSpeedBoost();
	}
	if (_stories) {
		if (ClickHandler::getActive()) {
			return false;
		}
		toggleFullScreen(_windowed);
	} else if (!_streamed) {
		return false;
	} else {
		playbackToggleFullScreen();
		playbackPauseResume();
	}
	return true;
}

QRect OverlayWidget::snapLimits() const {
	const auto centerX = (width() - _w) / 2;
	const auto centerY = _fullScreenVideo
		? (_minUsedTop + (_maxUsedHeight - _h) / 2)
		: (_skipTop + (_availableHeight - _h) / 2);
	return QRect(
		QPoint(
			std::min(width() - _w, centerX),
			std::min(height() - _h, centerY)),
		QPoint(std::max(0, centerX), std::max(_minUsedTop, centerY)));
}

void OverlayWidget::snapXY() {
	const auto limits = snapLimits();
	_x = std::clamp(_x, limits.left(), limits.right());
	_y = std::clamp(_y, limits.top(), limits.bottom());
}

void OverlayWidget::dragTo(QPoint position) {
	const auto limits = snapLimits();
	const auto wanted = QPoint(_xStart, _yStart) + (position - _mStart);
	_x = std::clamp(wanted.x(), limits.left(), limits.right());
	_y = std::clamp(wanted.y(), limits.top(), limits.bottom());
	const auto overshoot = [](int distance, int from, int till, int size) {
		return (from < till)
			? int(base::SafeRound(DragOvershoot(distance, size)))
			: 0;
	};
	_dragOvershoot = QPoint(
		overshoot(wanted.x() - _x, limits.left(), limits.right(), width()),
		overshoot(wanted.y() - _y, limits.top(), limits.bottom(), height()));
	update();
}

void OverlayWidget::resumeDragOvershoot() {
	// 回弹途中再次拖动时，从当前显示位置接着拖。
	const auto shown = dragOvershoot();
	_dragReturnAnimation.stop();
	_dragOvershoot = shown;
	_xStart += int(base::SafeRound(DragOvershootDistance(shown.x(), width())));
	_yStart += int(base::SafeRound(DragOvershootDistance(shown.y(), height())));
}

void OverlayWidget::startDragReturn() {
	if (_dragOvershoot.isNull()) {
		return;
	}
	_dragReturnAnimation.start([=] {
		if (!_dragReturnAnimation.animating()) {
			_dragOvershoot = QPoint();
		}
		update();
	}, 1., 0., kDragReturnDuration, anim::easeOutCubic);
}

void OverlayWidget::clearDragOvershoot() {
	_dragReturnAnimation.stop();
	_dragOvershoot = QPoint();
}

QPoint OverlayWidget::dragOvershoot() const {
	const auto ratio = _dragReturnAnimation.value(1.);
	return QPoint(
		int(base::SafeRound(_dragOvershoot.x() * ratio)),
		int(base::SafeRound(_dragOvershoot.y() * ratio)));
}

auto OverlayWidget::scaledRecognitionRect(QPoint position)
const -> std::optional<Platform::TextRecognition::RectWithText> {
	auto contentRect = finalContentRect();
	if (_rotation) {
		auto transform = QTransform();
		const auto center = rect::center(contentRect);
		transform.translate(center.x(), center.y());
		transform.rotate(-_rotation);
		transform.translate(-center.x(), -center.y());
		contentRect = transform.mapRect(contentRect);
		position = transform.map(position);
	}
	const auto imageSize = _staticContent.size()
		/ style::DevicePixelRatio();
	if (imageSize.isEmpty() || !contentRect.contains(position)) {
		return std::nullopt;
	}
	const auto scale = contentRect.width() / float64(imageSize.width());
	const auto &result = _translation->result().success
		? _translation->result()
		: _recognitionResult;
	for (const auto &item : result.items) {
		const auto &rect = item.rect;
		const auto scaledRect = QRect(
			contentRect.x() + int(rect.x() * scale),
			contentRect.y() + int(rect.y() * scale),
			int(rect.width() * scale),
			int(rect.height() * scale));
		if (scaledRect.contains(position)) {
			return Platform::TextRecognition::RectWithText{
				.text = item.text,
				.rect = scaledRect,
			};
		}
	}
	return std::nullopt;
}

bool OverlayWidget::recognitionTakesMouse(QPoint position) const {
	return recognitionInteractive()
		&& _recognitionResult.success
		&& !_recognitionResult.items.empty()
		&& (_recognition.selecting()
			|| _translation->selection().selecting()
			|| scaledRecognitionRect(position).has_value());
}

void OverlayWidget::updateRecognitionSelection(QPoint position) {
	const auto focus = activeRecognition().positionAt(
		position,
		finalContentRect(),
		_rotation,
		true);
	if (activeRecognition().updateFocus(focus)) {
		_translation->invalidateImage();
		update();
	}
}

void OverlayWidget::clearRecognitionSelection() {
	if (activeRecognition().clear()) {
		_translation->invalidateImage();
		update();
	}
}

bool OverlayWidget::copyRecognitionSelection() {
	const auto text = activeRecognition().selectedText();
	if (text.isEmpty()) {
		return false;
	}
	TextUtilities::SetClipboardText(TextForMimeData::Simple(text));
	showSaveMsgToastWith(
		QString(),
		{ tr::lng_text_copied(tr::now) },
		1000);
	return true;
}

void OverlayWidget::handleMouseMove(QPoint position) {
	if (_speedBoostFromMouse && !_speedBoostActive) {
		if (_speedBoostHoldTimer.isActive()) {
			_speedBoostDragAccum = position.x();
		}
	} else if (_speedBoostActive && _speedBoostFromMouse) {
		const auto delta = position.x() - _speedBoostDragAccum;
		_speedBoostDragAccum = position.x();
		const auto perUnit = float64(st::mediaviewSpeedBoostDragPerUnit);
		if (perUnit > 0.) {
			const auto speed = std::clamp(
				_speedBoostSpeed + delta / perUnit,
				kSpeedMin,
				kSpeedMax);
			if (_speedBoostSpeed != speed) {
				_speedBoostSpeed = speed;
				if (_streamed) {
					_streamed->instance.setSpeed(speed);
				}
				updateSpeedBoost();
			}
		}
	}
	updateOver(position);
	if (_lastAction.x() >= 0
		&& ((position - _lastAction).manhattanLength()
			>= st::mediaviewDeltaFromLastAction)) {
		_lastAction = QPoint(-st::mediaviewDeltaFromLastAction, -st::mediaviewDeltaFromLastAction);
	}
	if (activeRecognition().selecting()) {
		if (!activeRecognition().dragged()
			&& ((position - _mStart).manhattanLength()
				>= QApplication::startDragDistance())) {
			activeRecognition().setDragged(true);
		}
		updateRecognitionSelection(position);
		setCursor(style::cur_text);
		return;
	}
	if (_recognitionResult.success
		&& !_recognitionResult.items.empty()
		&& recognitionInteractive()) {
		if (scaledRecognitionRect(position)) {
			setCursor(style::cur_text);
		} else if (!_pressed) {
			updateCursor();
		}
	}
	if (_pressed) {
		if (!_dragging
			&& ((position - _mStart).manhattanLength()
				>= QApplication::startDragDistance())) {
			if (startHostMove()) {
				return;
			}
			_dragging = finalContentRect().contains(_mStart) ? 1 : -1;
			if (_dragging > 0) {
				resumeDragOvershoot();
				if (_w > width() || _h > _maxUsedHeight) {
					setCursor(style::cur_sizeall);
				} else {
					setCursor(style::cur_default);
				}
			}
		}
		if (_dragging > 0) {
			dragTo(position);
		}
	}
}

void OverlayWidget::updateOverRect(Over state) {
	using Type = Stories::SiblingType;
	switch (state) {
	case Over::Left:
		update(_stories ? _leftNavIcon : _leftNavOver);
		break;
	case Over::Right:
		update(_stories ? _rightNavIcon : _rightNavOver);
		break;
	case Over::LeftStories:
		update(_stories
			? _stories->sibling(Type::Left).layout.geometry
			: QRect());
		break;
	case Over::RightStories:
		update(_stories
			? _stories->sibling(Type::Right).layout.geometry
			: QRect());
		break;
	case Over::Name: update(_nameNav.united(_userpicNav)); break;
	case Over::Date: update(_dateNav); break;
	case Over::Save: update(_saveNavOver); break;
	case Over::Share: update(_shareNavOver); break;
	case Over::Rotate: update(_rotateNavOver); break;
	case Over::Draw: update(_drawNavOver); break;
	case Over::Icon: update(_docIconRect); break;
	case Over::Header: update(_headerNav); break;
	case Over::More: update(_moreNavOver); break;
	case Over::Recognize: update(_recognizeNavOver); break;
	case Over::FullScreen: update(_fullScreenNavOver); break;
	case Over::Close: update(_closeNavOver); break;
	}
}

bool OverlayWidget::updateOverState(Over newState) {
	bool result = true;
	if (_over != newState) {
		// 只收起自己的提示，不打断视频控制条等子控件的提示。
		if (!overTooltip(newState).isEmpty()) {
			Ui::Tooltip::Show(1000, this);
		} else if (!overTooltip(_over).isEmpty()) {
			Ui::Tooltip::Hide();
		}
		// 更多菜单只在点击时弹出，悬停不触发，避免误触。
		updateOverRect(_over);
		updateOverRect(newState);
		if (_over != Over::None) {
			_animations[_over] = crl::now();
			const auto i = _animationOpacities.find(_over);
			if (i != end(_animationOpacities)) {
				i->second.start(0);
			} else {
				_animationOpacities.emplace(_over, anim::value(1, 0));
			}
			if (!_stateAnimation.animating()) {
				_stateAnimation.start();
			}
		} else {
			result = false;
		}
		_over = newState;
		if (newState != Over::None) {
			_animations[_over] = crl::now();
			const auto i = _animationOpacities.find(_over);
			if (i != end(_animationOpacities)) {
				i->second.start(1);
			} else {
				_animationOpacities.emplace(_over, anim::value(0, 1));
			}
			if (!_stateAnimation.animating()) {
				_stateAnimation.start();
			}
		}
		updateCursor();
	}
	return result;
}

QString OverlayWidget::overTooltip(Over state) const {
	switch (state) {
	case Over::Left:
		return lightboxStyle() ? tr::extras_ViewerPrevious(tr::now) : QString();
	case Over::Right:
		return lightboxStyle() ? tr::extras_ViewerNext(tr::now) : QString();
	case Over::Save: return tr::lng_media_download(tr::now);
	case Over::Share: return tr::lng_mediaview_forward(tr::now);
	case Over::Rotate: return tr::extras_ViewerRotate(tr::now);
	case Over::More: return tr::extras_ViewerMore(tr::now);
	case Over::Draw: return tr::extras_ViewerDraw(tr::now);
	case Over::Recognize: return tr::extras_ViewerRecognizeText(tr::now);
	case Over::FullScreen:
		return _fullscreen
			? tr::extras_ViewerExitFullScreen(tr::now)
			: tr::extras_ViewerFullScreen(tr::now);
	case Over::Close: return tr::lng_close(tr::now);
	}
	return QString();
}

QString OverlayWidget::tooltipText() const {
	return overTooltip(_over);
}

QPoint OverlayWidget::tooltipPos() const {
	return QCursor::pos();
}

bool OverlayWidget::tooltipWindowActive() const {
	return isActive();
}

const style::Tooltip *OverlayWidget::tooltipSt() const {
	// 与聊天顶栏的提示间距一致，避免提示贴着指针。
	return &st::topBarTooltip;
}

void OverlayWidget::updateOver(QPoint pos) {
	ClickHandlerPtr lnk;
	auto lnkhost = (ClickHandlerHost*)nullptr;
	const auto captionShown = !_stories
		|| !_storyCaptionLayer->isHidden();
	if (isSaveMsgShown() && _saveMsg.contains(pos)) {
		auto textState = _saveMsgText.getState(pos - _saveMsg.topLeft() - QPoint(st::mediaviewSaveMsgPadding.left(), st::mediaviewSaveMsgPadding.top()), _saveMsg.width() - st::mediaviewSaveMsgPadding.left() - st::mediaviewSaveMsgPadding.right());
		lnk = textState.link;
		lnkhost = this;
	} else if (captionShown
		&& _captionRect.contains(pos)
		&& !_fullScreenVideo) {
		auto request = Ui::Text::StateRequestElided();
		const auto lineHeight = st::mediaviewCaptionStyle.font->height;
		request.lines = _captionRect.height() / lineHeight;
		request.removeFromEnd = _captionSkipBlockWidth;
		auto textState = _caption.getStateElided(pos - _captionRect.topLeft(), _captionRect.width(), request);
		lnk = textState.link;
		if (_stories && !lnk) {
			lnk = ensureCaptionExpandLink();
		}
		lnkhost = this;
	} else if (_stories
		&& captionShown
		&& captionGeometry().contains(pos)) {
		const auto padding = st::mediaviewCaptionPadding;
		const auto inner = captionGeometry().marginsRemoved(padding);
		const auto handler = _stories->lookupRepostHandler(
			pos - inner.topLeft());
		if (handler) {
			lnk = handler.link;
			lnkhost = handler.host;
			setCursor(style::cur_pointer);
			_cursorOverriden = true;
		}
	} else if (_groupThumbs && _groupThumbsRect.contains(pos)) {
		const auto point = pos - QPoint(_groupThumbsLeft, _groupThumbsTop);
		lnk = _groupThumbs->getState(point);
		lnkhost = this;
	} else if (_stories) {
		lnk = _stories->lookupAreaHandler(pos);
		lnkhost = this;
	}

	// retina
	if (pos.x() == width()) {
		pos.setX(pos.x() - 1);
	}
	if (pos.y() == height()) {
		pos.setY(pos.y() - 1);
	}

	if (_cursorOverriden && (!lnkhost || lnkhost == this)) {
		_cursorOverriden = false;
		setCursor(style::cur_default);
	}
	ClickHandler::setActive(lnk, lnkhost);

	if (_pressed || _dragging) return;

	using SiblingType = Stories::SiblingType;
	if (_fullScreenVideo) {
		updateOverState(Over::Video);
	} else if (_leftNavVisible
		&& _leftNav.contains(pos)
		&& !recognitionTakesMouse(pos)) {
		updateOverState(Over::Left);
	} else if (_rightNavVisible
		&& _rightNav.contains(pos)
		&& !recognitionTakesMouse(pos)) {
		updateOverState(Over::Right);
	} else if (_stories
		&& _stories->sibling(
			SiblingType::Left).layout.geometry.contains(pos)) {
		updateOverState(Over::LeftStories);
	} else if (_stories
		&& _stories->sibling(
			SiblingType::Right).layout.geometry.contains(pos)) {
		updateOverState(Over::RightStories);
	} else if (!_stories
		&& _from
		&& (_nameNav.contains(pos) || _userpicNav.contains(pos))) {
		updateOverState(Over::Name);
	} else if (!_stories
		&& _message
		&& _message->isRegular()
		&& _dateNav.contains(pos)) {
		updateOverState(Over::Date);
	} else if (!_stories && _headerHasLink && _headerNav.contains(pos)) {
		updateOverState(Over::Header);
	} else if (_saveVisible && _saveNav.contains(pos)) {
		updateOverState(Over::Save);
	} else if (_shareVisible && _shareNav.contains(pos)) {
		updateOverState(Over::Share);
	} else if (_rotateVisible && _rotateNav.contains(pos)) {
		updateOverState(Over::Rotate);
	} else if (_document
		&& documentBubbleShown()
		&& _docIconRect.contains(pos)) {
		updateOverState(Over::Icon);
	} else if (lightboxStyle() && _fullScreenNav.contains(pos)) {
		updateOverState(Over::FullScreen);
	} else if (lightboxStyle() && _closeNav.contains(pos)) {
		updateOverState(Over::Close);
	} else if (_moreNav.contains(pos)) {
		updateOverState(Over::More);
	} else if (_drawVisible && _drawNav.contains(pos)) {
		updateOverState(Over::Draw);
	} else if (_recognizeVisible && _recognizeNav.contains(pos)) {
		updateOverState(Over::Recognize);
	} else if (contentShown() && finalContentRect().contains(pos)) {
		if (_stories) {
			updateOverState(Over::Video);
		} else if (_streamed
			&& _document
			&& (_document->isVideoFile() || _document->isVideoMessage())) {
			updateOverState(Over::Video);
		} else if (!_streamed && _document && !_documentMedia->loaded()) {
			updateOverState(Over::Icon);
		} else if (_over != Over::None) {
			updateOverState(Over::None);
		}
	} else if (_over != Over::None) {
		updateOverState(Over::None);
	}
}

ClickHandlerPtr OverlayWidget::ensureCaptionExpandLink() {
	if (!_captionExpandLink) {
		const auto toggle = crl::guard(_widget, [=] {
			if (_stories) {
				_stories->showFullCaption();
			}
		});
		_captionExpandLink = std::make_shared<LambdaClickHandler>(toggle);
	}
	return _captionExpandLink;
}

void OverlayWidget::handleMouseRelease(
		QPoint position,
		Qt::MouseButton button) {
	updateOver(position);

	if (const auto activated = ClickHandler::unpressed()) {
		if (activated->url() == u"internal:show_saved_message"_q) {
			showSaveMsgFile();
			return;
		}
		// There may be a mention / hashtag / bot command link.
		// For now activate account for all activated links.
		// findWindow() will activate account.
		ActivateClickHandler(_widget, activated, {
			button,
			QVariant::fromValue(ClickHandlerContext{
				.itemId = _message ? _message->fullId() : FullMsgId(),
				.sessionWindow = base::make_weak(findWindow()),
				.show = _stories ? _stories->uiShow() : uiShow(),
				.dark = true,
			})
		});
		return;
	}

	if (activeRecognition().selecting()) {
		activeRecognition().setSelecting(false);
		if (activeRecognition().dragged()) {
			activeRecognition().setDragged(false);
			_over = _down = Over::None;
			_pressed = false;
			_dragging = 0;
			return;
		}
		activeRecognition().setDragged(false);
		clearRecognitionSelection();
	}

	if (_recognitionResult.success
		&& !_dragging
		&& !_recognitionResult.items.empty()
		&& recognitionInteractive()
		&& button == Qt::LeftButton) {
		if (const auto result = scaledRecognitionRect(position)) {
			TextUtilities::SetClipboardText(
				TextForMimeData::Simple(result->text));
			showSaveMsgToastWith(
				QString(),
				{ tr::lng_text_copied(tr::now) },
				1000);
			_over = _down = Over::None;
			_pressed = false;
			_dragging = 0;
			return;
		}
	}

	if (_over == Over::Name && _down == Over::Name) {
		if (_from) {
			if (!_windowed) {
				close();
			}
			if (const auto window = findWindow(true)) {
				window->showPeerInfo(_from);
				window->window().activate();
			}
		}
	} else if (_over == Over::Date && _down == Over::Date) {
		toMessage();
	} else if (_over == Over::Header && _down == Over::Header) {
		showMediaOverview();
	} else if (_over == Over::Save && _down == Over::Save) {
		downloadMedia();
	} else if (_over == Over::Share && _down == Over::Share && _stories) {
		_stories->shareRequested();
	} else if (_over == Over::Share && _down == Over::Share) {
		forwardMedia();
	} else if (_over == Over::FullScreen && _down == Over::FullScreen) {
		toggleFullScreen(!_fullscreen);
	} else if (_over == Over::Close && _down == Over::Close) {
		close();
	} else if (_over == Over::Rotate && _down == Over::Rotate) {
		playbackControlsRotate();
	} else if (_over == Over::Icon && _down == Over::Icon) {
		handleDocumentClick();
	} else if (_over == Over::More && _down == Over::More) {
		InvokeQueued(_widget, [=] { showDropdown(); });
	} else if (_over == Over::Draw && _down == Over::Draw) {
		draw();
	} else if (_over == Over::Recognize && _down == Over::Recognize) {
		recognize();
	} else if (_down == Over::Video) {
		if (_stories) {
			_stories->contentPressed(false);
		} else {
			_speedBoostHoldTimer.cancel();
			if (_speedBoostActive && _speedBoostFromMouse) {
				stopSpeedBoost();
			} else {
				_speedBoostFromMouse = false;
				if (_over == Over::Video
					&& _streamed
					&& !_window->mousePressCancelled()) {
					if (_sponsoredButton && _session && _message) {
						const auto sponsoredMessages
							= &_session->sponsoredMessages();
						const auto fullId = _message->fullId();
						const auto details = sponsoredMessages->lookupDetails(
							fullId);
						if (const auto link = details.link; !link.isEmpty()) {
							UrlClickHandler::Open(link);
							sponsoredMessages->clicked(fullId, true, true);
							hide();
						}
					} else {
						playbackPauseResume();
					}
				}
			}
		}
	} else if (_pressed) {
		if (_dragging) {
			if (_dragging > 0) {
				dragTo(position);
				startDragReturn();
			}
			_dragging = 0;
			setCursor(style::cur_default);
		} else if (button == Qt::LeftButton
			&& _over == Over::None
			&& (_showRecognitionResults || _translation->active())) {
			if (_showRecognitionResults) {
				recognize();
			} else {
				_translation->clear();
				update();
			}
		} else if (!_windowed
			&& position.y() > (lightboxStyle()
				? (_minUsedTop + ExtrasFeatures::MediaViewer::topBarHeight())
				: st::mediaviewTitleButton.height)
			&& (position - _lastAction).manhattanLength()
				>= st::mediaviewDeltaFromLastAction) {
			if (activeRecognition().hasSelection()) {
				clearRecognitionSelection();
			} else if (_themePreviewShown) {
				if (!_themePreviewRect.contains(position)) {
					close();
				}
			} else if (!_document
				|| documentContentShown()
				|| !documentBubbleShown()
				|| !_docRect.contains(position)) {
				if (zoomsByDoubleClickAt(position)) {
					_closeByClickTimer.callOnce(
						QApplication::doubleClickInterval());
				} else if (!_stories || _stories->closeByClickAt(position)) {
					close();
				}
			}
		}
		_pressed = false;
	}
	_down = Over::None;
	if (!isHidden()) {
		activateControls();
	}
}

bool OverlayWidget::handleContextMenu(std::optional<QPoint> position) {
	if (_layerBg->topShownLayer()) {
		return false;
	} else if (position) {
		if (!QRect(_x, _y, _w, _h).contains(*position)
				|| position->y() <= st::mediaviewTitleButton.height) {
			return false;
		}
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(
		_embeddedHost ? _body->window() : _window.get(),
		st::popupMenuWithIcons);
	_menu->setObjectName(u"media.contextMenu"_q);
	if (_dropdown) {
		_dropdown->hideMenu(true);
	}
	fillContextMenuActions(
		Ui::Menu::CreateAddActionCallback(_menu),
		position);

	if (_menu->empty()) {
		_menu = nullptr;
		return true;
	}
	if (_stories) {
		_stories->menuShown(true);
	}
	_menu->setDestroyedCallback(crl::guard(_widget, [=] {
		if (_stories) {
			_stories->menuShown(false);
		}
		activateControls();
		_receiveMouse = false;
		InvokeQueued(_widget, [=] { receiveMouse(); });
	}));

	using HistoryView::Reactions::AttachSelectorResult;
	const auto attached = _stories
		? _stories->attachReactionsToMenu(_menu.get(), QCursor::pos())
		: AttachSelectorResult::Skipped;
	if (attached == AttachSelectorResult::Failed) {
		_menu = nullptr;
		return true;
	} else if (attached == AttachSelectorResult::Attached) {
		_menu->popupPrepared();
	} else {
		_menu->popup(QCursor::pos());
	}
	activateControls();
	return true;
}

bool OverlayWidget::handleTouchEvent(not_null<QTouchEvent*> e) {
	if (e->device()->type() != base::TouchDevice::TouchScreen) {
		return false;
	} else if (e->type() == QEvent::TouchBegin
		&& !e->touchPoints().isEmpty()
		&& _widget->childAt(
			_widget->mapFromGlobal(
				e->touchPoints().cbegin()->screenPos().toPoint()))) {
		return false;
	}
	switch (e->type()) {
	case QEvent::TouchBegin: {
		if (_touchPress || e->touchPoints().isEmpty()) {
			break;
		}
		_touchTimer.callOnce(QApplication::startDragTime());
		_touchPress = true;
		_touchMove = _touchRightButton = false;
		_touchStart = e->touchPoints().cbegin()->screenPos().toPoint();
		activateControls();
	} break;

	case QEvent::TouchUpdate: {
		if (!_touchPress || e->touchPoints().isEmpty()) {
			break;
		}
		if (!_touchMove && (e->touchPoints().cbegin()->screenPos().toPoint() - _touchStart).manhattanLength() >= QApplication::startDragDistance()) {
			_touchMove = true;
		}
		activateControls();
	} break;

	case QEvent::TouchEnd: {
		if (!_touchPress) {
			break;
		}
		auto weak = base::make_weak(_widget);
		if (!_touchMove) {
			const auto button = _touchRightButton
				? Qt::RightButton
				: Qt::LeftButton;
			const auto position = _widget->mapFromGlobal(_touchStart);

			if (weak) handleMousePress(position, button);
			if (weak) handleMouseRelease(position, button);
			if (weak && _touchRightButton) {
				handleContextMenu(position);
			}
		} else if (_touchMove) {
			if ((!_leftNavVisible || !_leftNav.contains(_widget->mapFromGlobal(_touchStart))) && (!_rightNavVisible || !_rightNav.contains(_widget->mapFromGlobal(_touchStart)))) {
				QPoint d = (e->touchPoints().cbegin()->screenPos().toPoint() - _touchStart);
				if (d.x() * d.x() > d.y() * d.y() && (d.x() > st::mediaviewSwipeDistance || d.x() < -st::mediaviewSwipeDistance)) {
					moveToNext(d.x() > 0 ? -1 : 1);
				}
			}
		}
		if (weak) {
			_touchTimer.cancel();
			_touchPress = _touchMove = _touchRightButton = false;
		}
	} break;

	case QEvent::TouchCancel: {
		_touchPress = false;
		_touchTimer.cancel();
	} break;
	}
	e->accept();
	return true;
}

void OverlayWidget::toggleApplicationEventFilter(bool install) {
	if (!install) {
		_applicationEventFilter = nullptr;
		return;
	} else if (_applicationEventFilter) {
		return;
	}
	class Filter final : public QObject {
	public:
		explicit Filter(not_null<OverlayWidget*> owner) : _owner(owner) {
		}

	private:
		bool eventFilter(QObject *obj, QEvent *e) override {
			return obj && e && _owner->filterApplicationEvent(obj, e);
		}

		const not_null<OverlayWidget*> _owner;

	};

	_applicationEventFilter = std::make_unique<Filter>(this);
	qApp->installEventFilter(_applicationEventFilter.get());
}

bool OverlayWidget::filterApplicationEvent(
		not_null<QObject*> object,
		not_null<QEvent*> e) {
	const auto type = e->type();
	if (_embeddedHost && object->isWidgetType()) {
		const auto widget = static_cast<QWidget*>(object.get());
		if (widget->window() != _body->window()) {
			return false;
		}
		if (type == QEvent::KeyPress
			|| type == QEvent::KeyRelease
			|| type == QEvent::ShortcutOverride) {
			const auto layer = _layerBg->topShownLayer();
			for (auto target = widget; target; target = target->parentWidget()) {
				if (target == layer
					|| dynamic_cast<Ui::PopupMenu*>(target)) {
					return false;
				}
			}
		}
		if (type == QEvent::KeyPress && !_menu) {
			handleKeyPress(static_cast<QKeyEvent*>(e.get()));
			return true;
		}
		if (type == QEvent::KeyRelease && !_menu) {
			handleKeyRelease(static_cast<QKeyEvent*>(e.get()));
			return true;
		}
	}
	if (type == QEvent::ShortcutOverride) {
		const auto event = static_cast<QKeyEvent*>(e.get());
		const auto key = LayoutIndependentKey(event);
		const auto ctrl = event->modifiers().testFlag(Qt::ControlModifier);
		if (key == Qt::Key_F && ctrl && _streamed) {
			playbackToggleFullScreen();
			return true;
		} else if (key == Qt::Key_0 && ctrl) {
			zoomReset();
			return true;
		} else if (event == QKeySequence::SaveAs
			|| event == QKeySequence::Save) {
			event->accept();
			return true;
		}
		return false;
	} else if (type == QEvent::MouseMove
		|| type == QEvent::MouseButtonPress
		|| type == QEvent::MouseButtonRelease) {
		if (object->isWidgetType()
			&& static_cast<QWidget*>(object.get())->window() == _body->window()) {
			const auto mouseEvent = static_cast<QMouseEvent*>(e.get());
			const auto mousePosition = _body->mapFromGlobal(
				mouseEvent->globalPos());
			const auto delta = (mousePosition - _lastMouseMovePos);
			auto activate = delta.manhattanLength()
				>= st::mediaviewDeltaFromLastAction;
			if (activate) {
				_lastMouseMovePos = mousePosition;
			}
			if (type == QEvent::MouseButtonPress) {
				_mousePressed = true;
				activate = true;
			} else if (type == QEvent::MouseButtonRelease) {
				_mousePressed = false;
				activate = true;
			}
			if (activate) {
				activateControls();
			}
		}
	}
	return false;
}

void OverlayWidget::applyHideWindowWorkaround() {
	// QOpenGLWidget can't properly destroy a child widget if it is hidden
	// exactly after that, the child is cached in the backing store.
	// So on next paint we force full backing store repaint.
	if (!isHidden() && !_hideWorkaround) {
		_hideWorkaround = std::make_unique<Ui::RpWidget>(_window);
		const auto raw = _hideWorkaround.get();
		raw->setGeometry(_window->rect());
		raw->show();
		raw->paintRequest(
		) | rpl::on_next([=] {
			if (_hideWorkaround.get() == raw) {
				_hideWorkaround.release();
			}
			QPainter(raw).fillRect(raw->rect(), QColor(0, 1, 0, 1));
			crl::on_main(raw, [=] {
				delete raw;
			});
		}, raw->lifetime());
		raw->update();
		_widget->update();

		if (!Platform::IsMac()) {
			Ui::ForceFullRepaintSync(_window);
		}
		_hideWorkaround = nullptr;
	}
}

void OverlayWidget::showDropdown() {
	if (_menu) {
		_menu->hideMenu(true);
	}
	if (_dropdown) {
		_dropdown->lifetime().destroy();
	}
	_dropdown = base::make_unique_q<Ui::PopupMenu>(_body, st::popupMenuWithIcons);
	const auto raw = _dropdown.get();
	raw->setObjectName(u"media.moreMenu"_q);
	raw->events(
	) | rpl::filter([](not_null<QEvent*> event) {
		return event->type() == QEvent::Hide;
	}) | rpl::on_next([=] {
		if (_dropdown.get() == raw) {
			dropdownHidden();
		}
	}, raw->lifetime());
	fillContextMenuActions(Ui::Menu::CreateAddActionCallback(_dropdown));
	if (_dropdown->empty()) {
		_dropdown = nullptr;
		return;
	}
	moveDropdown();
	_dropdown->popupPrepared();
	if (_stories) {
		_stories->menuShown(true);
	}
}

void OverlayWidget::moveDropdown() {
	_dropdown->setForcedOrigin(lightboxStyle()
		? Ui::PanelAnimation::Origin::TopRight
		: Ui::PanelAnimation::Origin::BottomRight);
	// 顶栏从更多按钮下方展开，全屏从查看器右下角向上展开。
	const auto anchor = lightboxStyle()
		? QPoint(rect::right(_moreNav), rect::bottom(_moreNav))
		: QPoint(width(), height());
	_dropdown->prepareGeometryFor(_body->mapToGlobal(anchor));
}

void OverlayWidget::handleTouchTimer() {
	_touchRightButton = true;
}

void OverlayWidget::updateSaveMsg() {
	update(_saveMsg);
}

} // namespace View
} // namespace Media
