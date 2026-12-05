/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_widget_internal.h"

#include "apiwrap.h"
#include "base/platform/base_platform_info.h"
#include "core/application.h"
#include "data/data_document_media.h"
#include "data/data_media_rotation.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "extras/extras_settings.h"
#include "extras/features/media_viewer/viewer_host.h"
#include "extras/features/media_viewer/viewer_layout.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "media/stories/media_stories_view.h"
#include "media/streaming/media_streaming_document.h"
#include "media/streaming/media_streaming_player.h"
#include "media/view/media_view_group_thumbs.h"
#include "media/view/media_view_video_stream.h"
#include "styles/style_extras_styles.h"
#include "ui/gl/gl_window.h"
#include "ui/layers/layer_manager.h"
#include "ui/power_saving.h"
#include "ui/ui_utility.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtGui/QWindow>

namespace Media {
namespace View {
namespace {

constexpr auto kOverlayLoaderPriority = 2;

// 顶栏放不下时收起部分按钮，保留名字和时间的可读宽度。
constexpr auto kTopBarMinTextWidth = 96;

[[nodiscard]] Images::Options VideoThumbOptions(DocumentData *document) {
	const auto result = Images::Option::Blur;
	return (document && document->isVideoMessage())
		? (result | Images::Option::RoundCircle)
		: result;
}

} // namespace

PipDelegate::PipDelegate(QWidget *parent, not_null<Main::Session*> session)
: _parent(parent)
, _session(session) {
}

void PipDelegate::pipSaveGeometry(QByteArray geometry) {
	Core::App().settings().setVideoPipGeometry(geometry);
	Core::App().saveSettingsDelayed();
}

QByteArray PipDelegate::pipLoadGeometry() {
	return Core::App().settings().videoPipGeometry();
}

float64 PipDelegate::pipPlaybackSpeed() {
	return Core::App().settings().videoPlaybackSpeed();
}

QWidget *PipDelegate::pipParentWidget() {
	return _parent;
}

OverlayWidget::Streamed::Streamed(
	not_null<DocumentData*> quality,
	not_null<DocumentData*> original,
	HistoryItem *context,
	Data::FileOrigin origin,
	Fn<void()> waitingCallback)
: instance(quality, original, context, origin, std::move(waitingCallback)) {
}

OverlayWidget::Streamed::Streamed(
	not_null<PhotoData*> photo,
	Data::FileOrigin origin,
	Fn<void()> waitingCallback)
: instance(photo, origin, std::move(waitingCallback)) {
}

OverlayWidget::PipWrap::PipWrap(
	QWidget *parent,
	not_null<DocumentData*> document,
	Data::FileOrigin origin,
	not_null<DocumentData*> chosenQuality,
	HistoryItem *context,
	VideoQuality quality,
	std::shared_ptr<Streaming::Document> shared,
	bool screenshotProtected,
	FnMut<void()> closeAndContinue,
	FnMut<void()> destroy)
: delegate(parent, &document->session())
, wrapped(
	&delegate,
	document,
	origin,
	chosenQuality,
	context,
	quality,
	std::move(shared),
	screenshotProtected,
	std::move(closeAndContinue),
	std::move(destroy))
, screenshotProtected(screenshotProtected) {
}

bool OverlayWidget::canInitStreaming() const {
	return (_document && _documentMedia->canBePlayed())
		|| (_photo && _photo->videoCanBePlayed());
}

bool OverlayWidget::initStreaming(const StartStreaming &startStreaming) {
	Expects(canInitStreaming());

	if (_streamed) {
		return true;
	} else if (!prepareStreaming()) {
		return false;
	}

	const auto continuing = startStreaming.continueStreaming
		&& _pip
		&& (_pip->wrapped.shared().get()
			== _streamed->instance.shared().get());
	if (startStreaming.continueStreaming) {
		pipClosing();
		_pip = nullptr;
	}
	if (!continuing
		|| (!_streamed->instance.player().active()
			&& !_streamed->instance.player().finished())) {
		startStreamingPlayer(startStreaming);
	} else {
		if (_streamed->instance.player().ready()) {
			markStreamedReady();
		} else {
			_streamed->ready = false;
		}
		updatePlaybackState();
	}
	return true;
}

bool OverlayWidget::prepareStreaming() {
	initStreamingThumbnail();
	if (!createStreamingObjects()) {
		if (_document) {
			_document->setInappPlaybackFailed();
		} else {
			_photo->setVideoPlaybackFailed();
		}
		return false;
	}

	Core::App().updateNonIdle();

	_streamed->instance.player().updates(
	) | rpl::on_next_error([=](Streaming::Update &&update) {
		handleStreamingUpdate(std::move(update));
	}, [=](Streaming::Error &&error) {
		handleStreamingError(std::move(error));
	}, _streamed->instance.lifetime());

	_streamed->instance.switchQualityRequests(
	) | rpl::filter([=](int quality) {
		return !_quality.manual && _quality.height != quality;
	}) | rpl::on_next([=](int quality) {
		applyVideoQuality({
			.manual = 0,
			.height = uint32(quality),
		});
	}, _streamed->instance.lifetime());
	return true;
}

void OverlayWidget::startStreamingPlayer(
		const StartStreaming &startStreaming) {
	Expects(_streamed != nullptr);

	const auto &player = _streamed->instance.player();
	if (player.playing()) {
		if (!_streamed->withSound) {
			markStreamedReady();
			return;
		}
		pipClosing();
		_pip = nullptr;
	} else if (!player.paused() && !player.finished() && !player.failed()) {
		pipClosing();
		_pip = nullptr;
	} else if (_pip && _streamed->withSound) {
		return;
	}

	_streamedPosition = _document
		? startStreaming.startTime
		: _photo
		? _photo->videoStartPosition()
		: 0;
	startStreamingAt(_streamedPosition);
}

void OverlayWidget::markStreamedReady() {
	Expects(_streamed != nullptr);

	if (_streamed->ready) {
		return;
	}
	_streamed->ready = true;
	if (const auto sponsored = _streamed->sponsored.get()) {
		sponsored->start();
	}
}

void OverlayWidget::initStreamingThumbnail() {
	Expects(_photo || _document);

	_touchbarDisplay.fire(TouchBarItemType::Video);

	auto userpicImage = std::optional<Image>();
	const auto computePhotoThumbnail = [&] {
		const auto thumbnail = _photoMedia->image(Data::PhotoSize::Thumbnail);
		if (thumbnail) {
			return thumbnail;
		} else if (_peer && _peer->userpicPhotoId() == _photo->id) {
			if (const auto view = _peer->activeUserpicView(); view.cloud) {
				if (!view.cloud->isNull()) {
					userpicImage.emplace(base::duplicate(*view.cloud));
					return &*userpicImage;
				}
			}
		}
		return thumbnail;
	};
	const auto good = _videoCover
		? _videoCoverMedia->image(Data::PhotoSize::Large)
		: _document
		? _documentMedia->goodThumbnail()
		: _photoMedia->image(Data::PhotoSize::Large);
	const auto thumbnail = _videoCover
		? _videoCoverMedia->image(Data::PhotoSize::Small)
		: _document
		? _documentMedia->thumbnail()
		: computePhotoThumbnail();
	const auto blurred = _videoCover
		? _videoCoverMedia->thumbnailInline()
		: _document
		? _documentMedia->thumbnailInline()
		: _photoMedia->thumbnailInline();
	auto size = _photo
		? QSize(
			_photo->videoLocation(Data::PhotoSize::Large).width(),
			_photo->videoLocation(Data::PhotoSize::Large).height())
		: good
		? good->size()
		: _document->dimensions;
	if (size.isEmpty()) {
		return;
	}
	size = BoundDisplaySize(size);
	if (!_streamedQualityChangeFrame.isNull()) {
		setStaticContent(_streamedQualityChangeFrame.scaled(
			size,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation));
		return;
	} else if (!good && !thumbnail && !blurred) {
		return;
	}
	const auto options = VideoThumbOptions(_document);
	const auto goodOptions = (options & ~Images::Option::Blur);
	setStaticContent((good
		? good
		: thumbnail
		? thumbnail
		: blurred
		? blurred
		: Image::BlankMedia().get())->pixNoCache(
			size,
			{
				.options = good ? goodOptions : options,
				.outer = size / style::DevicePixelRatio(),
			}
		).toImage());
}

void OverlayWidget::streamingReady(Streaming::Information &&info) {
	markStreamedReady();
	if (_frameStepPending) {
		_frameStepThrottle.callOnce(0);
	}
	if (videoShown()) {
		if (_document
			&& _streamed
			&& _streamed->ready
			&& (!_chosenQuality || _chosenQuality == _document)) {
			if (const auto video = _document->video()) {
				video->realVideoSize = info.video.realSize;
			}
		}
		applyVideoSize();
		_streamedQualityChangeFrame = QImage();
		if (_streamed && _streamed->controls) {
			crl::on_main(_widget, [=] {
				if (_streamed && _streamed->controls) {
					_streamed->controls->updateSpeedToggleQuality();
				}
			});
		}
	} else {
		updateContentRect();
	}
	if (_streamed) {
		updatePlaybackState();
	}
}

void OverlayWidget::applyVideoSize() {
	const auto contentSize = style::ConvertScale(videoSize());
	if (contentSize != QSize(_width, _height)) {
		updateContentRect();
		_w = contentSize.width();
		_h = contentSize.height();
		contentSizeChanged();
	}
	updateContentRect();
}

bool OverlayWidget::createStreamingObjects() {
	Expects(_photo || _document);
	Expects(!_streamed);

	const auto origin = fileOrigin();
	const auto callback = [=] { waitingAnimationCallback(); };
	const auto video = _chosenQuality ? _chosenQuality : _document;
	if (video) {
		_streamed = std::make_unique<Streamed>(
			video,
			_document,
			_message,
			origin,
			callback);
	} else {
		_streamed = std::make_unique<Streamed>(_photo, origin, callback);
	}
	if (!_streamed->instance.valid()) {
		_streamed = nullptr;
		return false;
	}
	++_streamedCreated;
	_streamed->instance.setPriority(kOverlayLoaderPriority);
	_streamed->instance.lockPlayer();
	_streamed->withSound = video
		&& !video->isSilentVideo()
		&& (_document->isAudioFile()
			|| _document->isVideoFile()
			|| _document->isVoiceMessage()
			|| _document->isVideoMessage());
	if (streamingRequiresControls()) {
		_streamed->controls = std::make_unique<PlaybackControls>(
			_body,
			static_cast<PlaybackControls::Delegate*>(this),
			(lightboxStyle()
				? st::extrasViewerPlayback
				: st::extrasViewerPlaybackClassic));
		_streamed->controls->show();
		if (controllerAutoHides()) {
			// 新视频的控制条和其它控件一起出现，指针静止后再一起隐藏。
			activateControls();
		}
		_streamed->sponsored = PlaybackSponsored::Has(_message)
			? std::make_unique<PlaybackSponsored>(
				_streamed->controls.get(),
				uiShow(),
				_message)
			: nullptr;
		if (const auto sponsored = _streamed->sponsored.get()) {
			_layerBg->layerShownValue(
			) | rpl::on_next([=](bool shown) {
				sponsored->setPaused(shown);
			}, sponsored->lifetime());
		}
		refreshClipControllerGeometry();
	}
	return true;
}

void OverlayWidget::updatePowerSaveBlocker(
		const Player::TrackState &state) {
	Expects(_streamed != nullptr);

	const auto block = (_document != nullptr)
		&& _document->isVideoFile()
		&& !IsPausedOrPausing(state.state)
		&& !IsStoppedOrStopping(state.state);

	base::UpdatePowerSaveBlocker(
		_streamed->powerSaveBlocker,
		block,
		base::PowerSaveBlockType::PreventDisplaySleep,
		[] { return u"Video playback is active"_q; },
		[=] { return _body->window()->windowHandle(); });
}

QImage OverlayWidget::transformedShownContent() const {
	return transformShownContent(
		videoShown() ? currentVideoFrameImage() : _staticContent,
		finalContentRotation());
}

QImage OverlayWidget::transformShownContent(
		QImage content,
		int rotation) const {
	if (rotation) {
		content = RotateFrameImage(std::move(content), rotation);
	}
	if (videoShown()) {
		const auto requiredSize = videoSize();
		if (content.size() != requiredSize) {
			content = content.scaled(
				requiredSize,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation);
		}
	}
	return content;
}

void OverlayWidget::handleStreamingUpdate(Streaming::Update &&update) {
	using namespace Streaming;

	v::match(update.data, [&](Information &update) {
		streamingReady(std::move(update));
	}, [&](PreloadedVideo) {
		updatePlaybackState();
	}, [&](UpdateVideo update) {
		updateContentRect();
		Core::App().updateNonIdle();
		updatePlaybackState();
		_streamedPosition = update.position;
	}, [&](PreloadedAudio) {
		updatePlaybackState();
	}, [&](UpdateAudio) {
		updatePlaybackState();
	}, [](WaitingForData) {
	}, [](SpeedEstimate) {
	}, [](MutedByOther) {
	}, [&](Finished) {
		updatePlaybackState();
		if (base::take(_ttlDeferredClose) == _displayGeneration) {
			close();
		}
	});
}

void OverlayWidget::handleStreamingError(Streaming::Error &&error) {
	Expects(_document || _photo);

	cancelPendingFrameSteps();
	if (error == Streaming::Error::NotStreamable) {
		if (_document) {
			_document->setNotSupportsStreaming();
		} else {
			_photo->setVideoPlaybackFailed();
		}
	} else if (error == Streaming::Error::OpenFailed) {
		if (_document) {
			_document->setInappPlaybackFailed();
		} else {
			_photo->setVideoPlaybackFailed();
		}
	}
	if (canInitStreaming()) {
		updatePlaybackState();
	} else {
		redisplayContent();
	}
}

void OverlayWidget::refreshClipControllerGeometry() {
	if (!_streamed || !_streamed->controls) {
		return;
	}

	if (_groupThumbs && _groupThumbs->hiding()) {
		_groupThumbs = nullptr;
		_groupThumbsRect = QRect();
	}
	const auto controllerBottom = (_groupThumbs && !_fullScreenVideo)
		? _groupThumbsTop
		: height();
	const auto skip = st::mediaviewCaptionPadding.bottom();
	const auto controllerHeight = st::mediaviewControllerSize.height()
		+ (_streamed->controls->hasTimestamps()
			? st::mediaviewTimestampLabelHeight
			: 0);
	if (controllerOverContent()) {
		// 固定在查看器底部居中，不随视频尺寸和位置移动；有缩略图条时排在它上方。
		const auto controllerWidth = std::min(
			st::mediaviewControllerSize.width(),
			width() - 2 * st::extrasViewerNavSkip);
		const auto bottom = _groupThumbs
			? (_groupThumbsTop - st::extrasViewerControllerSkip)
			: (height() - st::extrasViewerGroupBottom);
		_streamed->controls->resize(controllerWidth, controllerHeight);
		_streamed->controls->move(
			(width() - controllerWidth) / 2,
			bottom - controllerHeight);
		Ui::SendPendingMoveResizeEvents(_streamed->controls.get());
		return;
	}
	const auto controllerWidth = std::min(
		st::mediaviewControllerSize.width(),
		width() - 2 * skip);
	_streamed->controls->resize(controllerWidth, controllerHeight);
	_streamed->controls->move(
		(width() - controllerWidth) / 2,
		(controllerBottom // Duplicated in recountSkipTop().
			- _streamed->controls->height()
			- st::mediaviewCaptionPadding.bottom()));
	Ui::SendPendingMoveResizeEvents(_streamed->controls.get());
}

int OverlayWidget::lightboxSidePadding() const {
	return std::clamp(
		width() / 9,
		st::extrasViewerNavSkip,
		st::extrasViewerContentPadding.left());
}

void OverlayWidget::collapseTopBarActions() {
	using namespace ExtrasFeatures::MediaViewer;
	const auto minRight = st::extrasViewerTopBarPadding.left()
		+ st::extrasViewerUserpicSize
		+ 2 * st::extrasViewerUserpicSkip
		+ style::ConvertScale(kTopBarMinTextWidth);
	const auto fits = [&] {
		const auto actions = int(_rotateVisible)
			+ int(_shareVisible)
			+ int(_saveVisible)
			+ int(_drawVisible)
			+ int(_recognizeVisible);
		const auto leftmost = topBarButtonRect(
			width(),
			_minUsedTop,
			kTopBarGroupSize + actions);
		return leftmost.x() >= minRight;
	};
	// 转发和保存在更多菜单里也有，先收起它们。
	for (const auto visible : { &_shareVisible, &_saveVisible }) {
		if (fits()) {
			return;
		}
		*visible = false;
	}
}

bool OverlayWidget::controllerOverContent() const {
	return lightboxStyle() && !_fullScreenVideo;
}

bool OverlayWidget::controllerAutoHides() const {
	return _fullScreenVideo || controllerOverContent();
}

bool OverlayWidget::pointerOverController() const {
	if (!controllerAutoHides() || !_streamed || !_streamed->controls) {
		return false;
	}
	const auto controls = _streamed->controls.get();
	return controls->isVisible()
		&& controls->rect().contains(controls->mapFromGlobal(QCursor::pos()));
}

void OverlayWidget::playbackControlsPlay() {
	playbackPauseResume();
	activateControls();
}

void OverlayWidget::playbackControlsPause() {
	playbackPauseResume();
	activateControls();
}

void OverlayWidget::playbackControlsToFullScreen() {
	playbackToggleFullScreen();
	activateControls();
}

void OverlayWidget::playbackControlsFromFullScreen() {
	playbackToggleFullScreen();
	activateControls();
}

void OverlayWidget::playbackControlsToPictureInPicture() {
	if (_streamed && _streamed->controls) {
		switchToPip();
	}
}

void OverlayWidget::playbackControlsRotate() {
	_oldGeometry = contentGeometry();
	_geometryAnimation.stop();
	if (_photo) {
		auto &storage = _photo->owner().mediaRotation();
		storage.set(_photo, storage.get(_photo) - 90);
		_rotation = storage.get(_photo);
		redisplayContent();
	} else if (_document) {
		auto &storage = _document->owner().mediaRotation();
		storage.set(_document, storage.get(_document) - 90);
		_rotation = storage.get(_document);
		if (videoShown()) {
			applyVideoSize();
		} else {
			redisplayContent();
		}
	}
	if (_opengl) {
		_geometryAnimation.start(
			[=] { update(); },
			0.,
			1.,
			st::widgetFadeDuration/*,
			st::easeOutCirc*/);
	}
}

void OverlayWidget::playbackPauseResume() {
	Expects(_streamed != nullptr);

	cancelPendingFrameSteps();
	_streamed->resumeOnCallEnd = false;
	if (_streamed->instance.player().failed()) {
		clearStreaming();
		if (!canInitStreaming() || !initStreaming()) {
			redisplayContent();
		}
	} else if (_streamed->instance.player().finished()
		|| !_streamed->instance.player().active()
		|| _streamedQualityChangeFinished) {
		_streamedQualityChangeFinished = false;
		_streamingStartPaused = false;
		restartAtSeekPosition(0);
	} else if (_streamed->instance.player().paused()) {
		_streamed->instance.resume();
		updatePlaybackState();
		playbackPauseMusic();
	} else {
		_streamed->instance.pause();
		updatePlaybackState();
	}
}

void OverlayWidget::cancelPendingFrameSteps() {
	_frameStepThrottle.cancel();
	_frameStepPending.reset();
}

void OverlayWidget::flushPendingFrameStep() {
	if (!_streamed || !_frameStepPending) {
		return;
	}
	const auto &player = _streamed->instance.player();
	if (!player.paused()) {
		cancelPendingFrameSteps();
		return;
	} else if (!player.ready()) {
		return;
	}
	const auto direction = *base::take(_frameStepPending);
	const auto anchor = player.frameStepAnchor(direction);
	if (!anchor) {
		return;
	}
	startStreamingAt(player.videoPosition(), direction, anchor);
	_frameStepThrottle.callOnce(kFrameStepThrottleMs);
}

void OverlayWidget::seekRelativeTime(crl::time time) {
	Expects(_streamed != nullptr);

	const auto &state = _streamed->instance.info().video.state;
	const auto position = state.position;
	const auto duration = state.duration;
	if (position == kTimeUnknown
		|| duration == kTimeUnknown
		|| duration == kDurationUnavailable) {
		return;
	}
	const auto newTime = std::clamp(
		position + time,
		crl::time(0),
		duration);
	restartAtSeekPosition(newTime);
}

void OverlayWidget::restartAtProgress(float64 progress) {
	Expects(_streamed != nullptr);

	const auto duration = _streamed->instance.info().video.state.duration;
	if (duration == kTimeUnknown
		|| duration == kDurationUnavailable) {
		return;
	}
	restartAtSeekPosition(
		duration * std::clamp(progress, 0., 1.));
}

void OverlayWidget::startStreamingAt(crl::time position) {
	cancelPendingFrameSteps();
	startStreamingAt(position, Streaming::FrameSeek::None, std::nullopt);
}

void OverlayWidget::startStreamingAt(
		crl::time position,
		Streaming::FrameSeek frameSeek,
		std::optional<int64> videoSeekPts) {
	Expects(_streamed != nullptr);

	// videoStart already reports the position of a new document
	const auto reportSeek = _smtcSink && (_smtcDocument == _document);
	if (videoShown()) {
		_streamed->instance.saveFrameToCover();
		const auto saved = base::take(_rotation);
		setStaticContent(transformedShownContent());
		_rotation = saved;
		updateContentRect();
	}
	const auto overrideDuration = _stories
		|| (_chosenQuality && _chosenQuality != _document);
	auto options = Streaming::PlaybackOptions{
		.position = position,
		.durationOverride = ((overrideDuration
			&& _document
			&& _document->hasDuration())
			? _document->duration()
			: crl::time(0)),
		.hwAllowed = Core::App().settings().hardwareAcceleratedVideo(),
		.seekable = !_stories,
		.frameSeek = frameSeek,
		.videoSeekPts = videoSeekPts,
	};
	if (!_streamed->withSound) {
		options.mode = Streaming::Mode::Video;
		options.loop = !_stories;
	} else {
		Assert(_document != nullptr);
		const auto messageId = _message ? _message->fullId() : FullMsgId();
		options.audioId = AudioMsgId(_document, messageId);
		options.speed = _stories
			? 1.
			: Core::App().settings().videoPlaybackSpeed();
		if (_pip) {
			pipClosing();
			_pip = nullptr;
		}
	}
	if (_speedBoostActive) {
		options.speed = _speedBoostSpeed;
	}
	_streamed->instance.play(options);
	if (_streamingStartPaused || frameSeek != Streaming::FrameSeek::None) {
		_streamed->instance.pause();
	} else {
		playbackPauseMusic();
		_streamedQualityChangeFinished = false;
	}
	_streamed->pausedBySeek = false;

	updatePlaybackState();
	if (reportSeek) {
		_smtcSink->videoSeeked();
	}
}

bool OverlayWidget::streamedDocumentLoadFailed() const {
	Expects(_streamed != nullptr);

	return _document
		&& (_streamed->instance.player().failed()
			== Streaming::Error::LoadFailed);
}

void OverlayWidget::playbackControlsSeekProgress(crl::time position) {
	Expects(_streamed != nullptr);

	if (!_streamed->instance.player().paused()
		&& !_streamed->instance.player().finished()
		&& (_streamed->instance.player().failed()
			!= Streaming::Error::LoadFailed)) {
		_streamed->pausedBySeek = true;
		playbackPauseResume();
	}
}

void OverlayWidget::playbackControlsSeekFinished(crl::time position) {
	Expects(_streamed != nullptr);

	if (_streamed->instance.player().failed()
		== Streaming::Error::LoadFailed) {
		restartFailedStreamingAt(position);
	} else {
		_streamingStartPaused = !_streamed->pausedBySeek
			&& !_streamed->instance.player().finished();
		restartAtSeekPosition(position);
	}
	activateControls();
}

void OverlayWidget::playbackControlsVolumeChanged(float64 volume) {
	if (_streamed) {
		Player::mixer()->setVideoVolume(volume);
	} else if (_videoStream) {
		_videoStream->setVolume(volume);
	}
	Core::App().settings().setVideoVolume(volume);
	Core::App().saveSettingsDelayed();
}

float64 OverlayWidget::playbackControlsCurrentVolume() {
	return Core::App().settings().videoVolume();
}

void OverlayWidget::playbackControlsVolumeToggled() {
	const auto volume = Core::App().settings().videoVolume();
	playbackControlsVolumeChanged(volume ? 0. : _lastPositiveVolume);
	activateControls();
}

void OverlayWidget::playbackControlsVolumeChangeFinished() {
	const auto volume = Core::App().settings().videoVolume();
	if (volume > 0.) {
		_lastPositiveVolume = volume;
	}
	activateControls();
}

void OverlayWidget::playbackControlsSpeedChanged(float64 speed) {
	DEBUG_LOG(("Media playback speed: change to %1.").arg(speed));
	if (_document) {
		DEBUG_LOG(("Media playback speed: %1 to settings.").arg(speed));
		Core::App().settings().setVideoPlaybackSpeed(speed);
		Core::App().saveSettingsDelayed();
	}
	if (_streamed && _streamed->controls && !_stories) {
		DEBUG_LOG(("Media playback speed: %1 to _streamed.").arg(speed));
		_streamed->instance.setSpeed(speed);
	}
}

float64 OverlayWidget::playbackControlsCurrentSpeed(bool lastNonDefault) {
	return Core::App().settings().videoPlaybackSpeed(lastNonDefault);
}

std::vector<VideoQuality> OverlayWidget::playbackControlsQualities() {
	if (!_document) {
		return {};
	}
	const auto &list = _document->resolveQualities(_message);
	if (list.empty()) {
		return {};
	}
	auto result = std::vector<VideoQuality>();
	result.reserve(list.size() + 1);
	const auto add = [&](not_null<DocumentData*> quality) {
		const auto original = (quality == _document);
		const auto height = original
			? quality->resolveOriginalVideoQuality()
			: quality->resolveVideoQuality();
		if (!height) {
			return;
		}
		const auto value = VideoQuality{
			.manual = 1u,
			.height = uint32(height),
			.original = original ? 1u : 0u,
		};
		if (!ranges::contains(result, value)) {
			result.push_back(value);
		}
	};
	if (!_document->filepath(true).isEmpty()) {
		add(_document);
	}
	for (const auto &quality : list) {
		add(quality);
	}
	return result;
}

VideoQuality OverlayWidget::playbackControlsCurrentQuality() {
	if (!_chosenQuality) {
		return _quality;
	}
	const auto original = (_chosenQuality == _document);
	return {
		.manual = _quality.manual,
		.height = uint32(original
			? _chosenQuality->resolveOriginalVideoQuality()
			: _chosenQuality->resolveVideoQuality()),
		.original = original ? 1u : 0u,
	};
}

void OverlayWidget::playbackControlsQualityChanged(VideoQuality quality) {
	applyVideoQuality({
		.manual = uint32(quality.height ? 1 : 0),
		.height = quality.height,
		.original = quality.original,
	});
}

void OverlayWidget::applyVideoQuality(VideoQuality value) {
	if (_quality == value) {
		return;
	}
	_quality = value;
	Core::App().settings().setVideoQuality(value);
	Core::App().saveSettingsDelayed();

	if (!_document) {
		return;
	}
	const auto resolved = _document->chooseQuality(_message, _quality);
	if (_chosenQuality == resolved) {
		return;
	}
	_chosenQuality = resolved;
	if (_streamed && _streamed->instance.ready()) {
		_streamedQualityChangeFrame = currentVideoFrameImage();
	}
	if (_streamed
		&& (!_streamed->instance.player().active()
			|| _streamed->instance.player().finished())) {
		_streamedQualityChangeFinished = true;
	}
	_streamingStartPaused = _streamedQualityChangeFinished
		|| (_streamed && _streamed->instance.player().paused());
	const auto wasFullScreen = _fullScreenVideo;
	clearStreaming();
	const auto time = _streamedPosition;
	const auto startStreaming = StartStreaming(false, time);
	if (!canInitStreaming() || !initStreaming(startStreaming)) {
		redisplayContent();
	} else {
		restoreReplacedStreaming(wasFullScreen);
	}
}

void OverlayWidget::restoreReplacedStreaming(bool wasFullScreen) {
	if (_fullScreenVideo != wasFullScreen) {
		_fullScreenVideo = wasFullScreen;
		if (_streamed->controls) {
			_streamed->controls->setInFullScreen(_fullScreenVideo);
		}
	}
	refreshCaption();
}

void OverlayWidget::switchToPip() {
	Expects(_streamed != nullptr);
	Expects(_document != nullptr);

	const auto document = _document;
	const auto messageId = _message ? _message->fullId() : FullMsgId();
	const auto topicRootId = _topicRootId;
	const auto monoforumPeerId = _monoforumPeerId;
	const auto viewerHost = QPointer<Ui::RpWidget>(
		_embeddedHost
			? static_cast<Ui::RpWidget*>(_body->parentWidget())
			: nullptr);
	const auto embedded = (_embeddedHost != nullptr);
	const auto closeAndContinue = [=] {
		_showAsPip = false;
		auto request = OpenRequest(
			findWindow(false),
			document,
			document->owner().message(messageId),
			topicRootId,
			monoforumPeerId,
			true);
		if (embedded) {
			if (!viewerHost) {
				return;
			}
			request.setEmbeddedHost(not_null{ viewerHost.data() });
		}
		show(std::move(request));
	};
	_showAsPip = true;
	_pip = std::make_unique<PipWrap>(
		_body->window(),
		document,
		fileOrigin(),
		_chosenQuality ? _chosenQuality : document,
		_message,
		_quality,
		_streamed->instance.shared(),
		_screenshotProtected,
		closeAndContinue,
		[=] {
			pipClosing();
			_pip = nullptr;
		});

	if (const auto raw = _message) {
		raw->history()->owner().itemRemoved(
		) | rpl::filter([=](not_null<const HistoryItem*> item) {
			return (raw == item);
		}) | rpl::on_next([=] {
			pipClosing();
			_pip = nullptr;
		}, _pip->lifetime);
	}
	Core::App().passcodeLockChanges(
	) | rpl::filter(
		rpl::mappers::_1
	) | rpl::on_next([=] {
		pipClosing();
		_pip = nullptr;
	}, _pip->lifetime);
	_pipShown = computeShownMedia().window;

	if (isHidden()) {
		clearBeforeHide();
		clearAfterHide();
	} else {
		close();
		if (viewerHost) {
			viewerHost->window()->activateWindow();
			return;
		}
		if (const auto window = Core::App().activeWindow()) {
			window->activate();
		}
	}
}

void OverlayWidget::playbackToggleFullScreen() {
	Expects(_streamed != nullptr);

	if (_stories
		|| !videoShown()
		|| (!_streamed->controls && !_fullScreenVideo)) {
		return;
	}
	_fullScreenVideo = !_fullScreenVideo;
	if (_fullScreenVideo) {
		_fullScreenZoomCache = _zoom;
	}
	// 窗口内模式下视频全屏连带窗口全屏，退出时只撤销由视频带来的那次。
	if (_fullScreenVideo && inWindowShown()) {
		toggleFullScreen(true);
		_fullscreenForVideo = true;
	} else if (!_fullScreenVideo && _fullscreenForVideo) {
		toggleFullScreen(false);
	}
	resizeCenteredControls();
	recountSkipTop();
	setZoomLevel(
		_fullScreenVideo ? kZoomToScreenLevel : _fullScreenZoomCache,
		true);
	if (_streamed->controls) {
		if (!_fullScreenVideo) {
			_streamed->controls->showAnimated();
		}
		_streamed->controls->setInFullScreen(_fullScreenVideo);
	}
	if (!_fullScreenVideo) {
		// 全屏期间其它控件可能已自动隐藏，退出时和控制条一起显示翻页按钮与缩略图条。
		activateControls();
	}
	_touchbarFullscreenToggled.fire_copy(_fullScreenVideo);
	updateControls();
	update();
}

void OverlayWidget::playbackPauseOnCall() {
	Expects(_streamed != nullptr);

	if (_streamed->instance.player().finished()
		|| _streamed->instance.player().paused()) {
		return;
	}
	_streamed->resumeOnCallEnd = true;
	_streamed->instance.pause();
	updatePlaybackState();
}

void OverlayWidget::playbackResumeOnCall() {
	Expects(_streamed != nullptr);

	if (_streamed->resumeOnCallEnd) {
		_streamed->resumeOnCallEnd = false;
		_streamed->instance.resume();
		updatePlaybackState();
		playbackPauseMusic();
	}
}

void OverlayWidget::playbackPauseMusic() {
	Expects(_streamed != nullptr);

	if (!_streamed->withSound) {
		return;
	}
	Player::instance()->pause(AudioMsgId::Type::Voice);
	Player::instance()->pause(AudioMsgId::Type::Song);
}

void OverlayWidget::updatePlaybackState() {
	Expects(_streamed != nullptr);

	refreshSystemMediaControls();
	if (!_streamed->controls && !_stories) {
		return;
	}
	const auto state = _streamed->instance.player().prepareLegacyState();
	if (state.position != kTimeUnknown && state.length != kTimeUnknown) {
		_streamedPosition = state.position;
		if (_streamed->controls) {
			_streamed->controls->updatePlayback(state);
			_streamed->controls->updateSpeedToggleQuality();
			_touchbarTrackState.fire_copy(state);
			updatePowerSaveBlocker(state);
		}
		if (_stories) {
			_stories->updatePlayback(state);
		}
	}
}

void OverlayWidget::setSystemMediaControls(
		SystemMediaControlsVideoSink *sink) {
	_smtcSink = sink;
}

void OverlayWidget::refreshSystemMediaControls() {
	if (!_smtcSink) {
		return;
	}
	const auto self = static_cast<SystemMediaControlsVideoDelegate*>(this);
	if (!_streamed || !_streamed->withSound) {
		_smtcSink->videoFinish(self);
		return;
	}
	const auto &player = _streamed->instance.player();
	const auto state = player.prepareLegacyState();
	if (state.position == kTimeUnknown || state.length == kTimeUnknown) {
		return;
	}
	const auto channel = _from && _from->isBroadcast();
	const auto filename = _document ? _document->filename() : QString();
	auto title = channel ? _fromName : filename;
	if (title.isEmpty()) {
		title = _fromName;
	}
	auto video = SystemMediaControlsVideoSink::VideoState{
		.title = title,
		.artist = channel ? filename : _fromName,
		.position = std::max(state.position, int64(0)),
		.duration = std::max(state.length, int64(0)),
		.speed = _streamed->instance.speed(),
		.playing = (!player.paused() && !player.finished()),
		.nextAvailable = _rightNavVisible,
		.previousAvailable = _leftNavVisible,
		.seekable = !_stories,
		.speedControllable = (_streamed->controls != nullptr)
			&& !_stories
			&& Media::Audio::SupportsSpeedControl(),
	};
	if (_smtcDocument != _document) {
		_smtcDocument = _document;
		_smtcThumbnailSet = false;
		_smtcSink->videoStart(self, video);
	} else {
		_smtcSink->videoUpdate(video);
	}
	if (!_screenshotProtected && !_smtcThumbnailSet) {
		const auto cover = systemMediaControlsThumbnail();
		if (!cover.isNull()) {
			_smtcSink->videoSetThumbnail(cover);
			_smtcThumbnailSet = true;
		}
	}
}

QImage OverlayWidget::systemMediaControlsThumbnail() const {
	const auto original = [](Image *image) {
		return image ? image->original() : QImage();
	};
	auto result = QImage();
	if (_videoCover
		&& _videoCoverMedia
		&& _videoCover == LookupVideoCover(_document, _message)) {
		result = original(_videoCoverMedia->image(Data::PhotoSize::Large));
		if (result.isNull()) {
			result = original(
				_videoCoverMedia->image(Data::PhotoSize::Small));
		}
	} else if (_documentMedia && !_videoCover) {
		result = original(_documentMedia->goodThumbnail());
		if (result.isNull()) {
			result = original(_documentMedia->thumbnail());
		}
	}
	if (result.isNull() && videoShown()) {
		result = currentVideoFrameImage();
	}
	return result;
}

void OverlayWidget::finishSystemMediaControls() {
	if (_smtcSink) {
		_smtcSink->videoFinish(
			static_cast<SystemMediaControlsVideoDelegate*>(this));
	}
	_smtcDocument = nullptr;
}

void OverlayWidget::smtcPlay() {
	if (!_streamed) {
		return;
	}
	const auto &player = _streamed->instance.player();
	if (player.paused() || player.finished() || !player.active()) {
		playbackPauseResume();
	}
}

void OverlayWidget::smtcPause() {
	if (!_streamed) {
		return;
	}
	const auto &player = _streamed->instance.player();
	if (!player.paused() && !player.finished() && player.active()) {
		playbackPauseResume();
	}
}

void OverlayWidget::smtcPlayPause() {
	if (_streamed) {
		playbackPauseResume();
	}
}

void OverlayWidget::smtcStop() {
	close();
}

void OverlayWidget::smtcNext() {
	moveToNext(1);
}

void OverlayWidget::smtcPrevious() {
	moveToNext(-1);
}

void OverlayWidget::smtcSeek(crl::time position) {
	if (!_streamed) {
		return;
	}
	_streamingStartPaused = _streamed->instance.player().paused();
	restartAtSeekPosition(position);
	activateControls();
}

void OverlayWidget::smtcSetVolume(float64 volume) {
	if (_streamed && _streamed->controls) {
		_streamed->controls->updatePlaybackVolume(volume);
	} else {
		playbackControlsVolumeChanged(volume);
	}
	playbackControlsVolumeChangeFinished();
}

void OverlayWidget::smtcSetSpeed(float64 speed) {
	if (_streamed && _streamed->controls && !_stories && !_speedBoostActive) {
		_streamed->controls->updatePlaybackSpeed(speed);
		updatePlaybackState();
	}
}

} // namespace View
} // namespace Media
