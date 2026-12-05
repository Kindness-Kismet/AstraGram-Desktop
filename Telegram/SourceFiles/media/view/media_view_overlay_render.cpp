/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_widget_internal.h"

#include "apiwrap.h"
#include "api/api_polls.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "core/core_screenshot_protection.h"
#include "data/data_document_media.h"
#include "data/data_group_call.h"
#include "data/data_photo_media.h"
#include "data/data_poll.h"
#include "data/data_session.h"
#include "data/components/sponsored_messages.h"
#include "extras/extras_settings.h"
#include "extras/features/media_viewer/viewer_host.h"
#include "extras/features/media_viewer/viewer_layout.h"
#include "history/history.h"
#include "history/history_item_components.h"
#include "history/history_item_helpers.h"
#include "history/view/history_view_group_call_bar.h"
#include "history/view/reactions/history_view_reactions_selector.h"
#include "lang/lang_keys.h"
#include "layout/layout_document_generic_preview.h"
#include "main/main_session.h"
#include "media/stories/media_stories_view.h"
#include "media/streaming/media_streaming_player.h"
#include "media/view/media_view_group_thumbs.h"
#include "media/view/media_view_overlay_opengl.h"
#include "media/view/media_view_overlay_raster.h"
#include "media/view/media_view_overlay_rhi.h"
#include "media/view/media_view_video_stream.h"
#include "platform/platform_overlay_widget.h"
#include "platform/platform_text_recognition.h"
#include "styles/style_chat.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_chat_style.h"
#include "styles/style_extras_styles.h"
#include "styles/style_menu_icons.h"
#include "ui/cached_round_corners.h"
#include "ui/chat/chat_style.h"
#include "ui/controls/file_preview.h"
#include "ui/controls/ttl_media.h"
#include "ui/power_saving.h"
#include "ui/text/format_values.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/ui_utility.h"
#include "ui/widgets/rp_window.h"
#include "ui/wrap/padding_wrap.h"
#include "window/themes/window_theme_preview.h"
#include "window/window_session_controller.h"

#include <QtCore/QBuffer>
#include <QtGui/QPainterPathStroker>
#include <QtGui/QWindow>
#include <QtWidgets/QGraphicsOpacityEffect>

namespace Media {
namespace View {
namespace {

constexpr auto kLeftSiblingTextureIndex = 1;
constexpr auto kRightSiblingTextureIndex = 2;

// 窗口内顶栏的文字和分隔线不透明度。
constexpr auto kTopBarSecondaryOpacity = 0.62;
constexpr auto kTopBarSeparatorOpacity = 0.2;

// 窗口内翻页按钮的底色强度：常驻约为白色 10%，悬停约为 22%。
constexpr auto kLightboxNavIdleLevel = 0.36;
constexpr auto kLightboxNavOverLevel = 0.8;

void RefreshCaptionQuoteCaches(
		Ui::Text::QuotePaintCache &blockquote,
		Ui::Text::QuotePaintCache &pre) {
	const auto withAlpha = [](QColor color, float64 opacity) {
		color.setAlpha(int(opacity * 255));
		return color;
	};

	const auto accent = st::mediaviewTextLinkFg->c;
	blockquote.bg = withAlpha(accent, Ui::kDefaultBgOpacity);
	blockquote.outlines[0] = withAlpha(accent, Ui::kDefaultOutline1Opacity);
	blockquote.outlines[1] = blockquote.outlines[2] = QColor(0, 0, 0, 0);
	blockquote.icon = accent;

	const auto mono = st::mediaviewCaptionFg->c;
	pre.bg = QColor(0, 0, 0, 192);
	pre.outlines[0] = withAlpha(mono, Ui::kDefaultOutline1Opacity);
	pre.outlines[1] = pre.outlines[2] = QColor(0, 0, 0, 0);
	pre.header = withAlpha(mono, Ui::kDefaultOutline2Opacity);
	pre.icon = withAlpha(mono, Ui::kDefaultOutline3Opacity);
}

} // namespace

void OverlayWidget::updateControls() {
	if (_document && documentBubbleShown()) {
		_docRect = QRect(
			(width() - st::mediaviewFileSize.width()) / 2,
			_minUsedTop + (_maxUsedHeight - st::mediaviewFileSize.height()) / 2,
			st::mediaviewFileSize.width(),
			st::mediaviewFileSize.height());
		_docIconRect = QRect(
			_docRect.x() + st::mediaviewFilePadding,
			_docRect.y() + st::mediaviewFilePadding,
			st::mediaviewFileIconSize,
			st::mediaviewFileIconSize);
		if (_document->loading()) {
			_docDownload->hide();
			_docSaveAs->hide();
			_docCancel->moveToLeft(_docRect.x() + 2 * st::mediaviewFilePadding + st::mediaviewFileIconSize, _docRect.y() + st::mediaviewFilePadding + st::mediaviewFileLinksTop);
			_docCancel->show();
		} else {
			if (_documentMedia->loaded(true)) {
				_docDownload->hide();
				_docSaveAs->moveToLeft(_docRect.x() + 2 * st::mediaviewFilePadding + st::mediaviewFileIconSize, _docRect.y() + st::mediaviewFilePadding + st::mediaviewFileLinksTop);
				_docSaveAs->show();
				_docCancel->hide();
			} else {
				_docDownload->moveToLeft(_docRect.x() + 2 * st::mediaviewFilePadding + st::mediaviewFileIconSize, _docRect.y() + st::mediaviewFilePadding + st::mediaviewFileLinksTop);
				_docDownload->show();
				_docSaveAs->moveToLeft(_docRect.x() + 2.5 * st::mediaviewFilePadding + st::mediaviewFileIconSize + _docDownload->width(), _docRect.y() + st::mediaviewFilePadding + st::mediaviewFileLinksTop);
				_docSaveAs->show();
				_docCancel->hide();
			}
		}
		updateDocSize();
	} else {
		_docIconRect = QRect(
			(width() - st::mediaviewFileIconSize) / 2,
			_minUsedTop + (_maxUsedHeight - st::mediaviewFileIconSize) / 2,
			st::mediaviewFileIconSize,
			st::mediaviewFileIconSize);
		_docDownload->hide();
		_docSaveAs->hide();
		_docCancel->hide();
	}
	radialStart();

	updateThemePreviewGeometry();

	const auto story = _stories ? _stories->story() : nullptr;
	const auto lightbox = lightboxStyle();
	const auto overSize = lightbox
		? st::extrasViewerTopBarButton
		: st::mediaviewIconOver;
	const auto overRect = QRect(QPoint(), QSize(overSize, overSize));
	_saveVisible = computeSaveButtonVisible();
	_shareVisible = (story && story->canShare())
		|| (lightbox && _message && _message->allowsForward());
	_rotateVisible = !_themePreviewShown && !story;
	_drawVisible = _drawButtonEnabled
		&& !_themePreviewShown
		&& !story
		&& !(_message
			&& _message->media()
			&& _message->media()->ttlSeconds())
		&& (_photo || (_document && _document->isImage()));
	_recognizeVisible = _recognitionResult.success
		&& !_recognitionResult.items.empty();
	if (lightbox) {
		collapseTopBarActions();
	}
	const auto navRect = [&](int i) {
		if (lightbox) {
			// 顶栏自右向左：关闭、更多、全屏，其余媒体操作排在全屏左侧。
			return ExtrasFeatures::MediaViewer::topBarButtonRect(
				width(),
				_minUsedTop,
				(i == 1) ? 2 : (i + 2));
		}
		return QRect(
			width() - st::mediaviewIconSize.width() * i,
			height() - st::mediaviewIconSize.height(),
			st::mediaviewIconSize.width(),
			st::mediaviewIconSize.height());
	};
	auto index = 1;
	_moreNav = navRect(index);
	_moreNavOver = style::centerrect(_moreNav, overRect);
	_moreNavIcon = style::centerrect(_moreNav, st::mediaviewMore);
	++index;
	_rotateNav = navRect(index);
	_rotateNavOver = style::centerrect(_rotateNav, overRect);
	_rotateNavIcon = style::centerrect(_rotateNav, st::mediaviewRotate);
	if (_rotateVisible) {
		++index;
	}
	_shareNav = navRect(index);
	_shareNavOver = style::centerrect(_shareNav, overRect);
	_shareNavIcon = style::centerrect(_shareNav, st::mediaviewShare);
	if (_shareVisible) {
		++index;
	}
	_saveNav = navRect(index);
	_saveNavOver = style::centerrect(_saveNav, overRect);
	_saveNavIcon = style::centerrect(_saveNav, st::mediaviewSave);
	if (_saveVisible) {
		++index;
	}
	_drawNav = navRect(index);
	_drawNavOver = style::centerrect(_drawNav, overRect);
	_drawNavIcon = style::centerrect(_drawNav, st::mediaviewDraw);
	if (_drawVisible) {
		++index;
	}
	_recognizeNav = navRect(index);
	_recognizeNavOver = style::centerrect(_recognizeNav, overRect);
	_recognizeNavIcon = style::centerrect(_recognizeNav, st::mediaviewRecognize);
	Assert(st::mediaviewSave.size() == st::mediaviewSaveLocked.size());
	if (lightbox) {
		using namespace ExtrasFeatures::MediaViewer;
		_closeNav = topBarButtonRect(width(), _minUsedTop, 1);
		_fullScreenNav = _embeddedHost ? QRect() : topBarButtonRect(
			width(),
			_minUsedTop,
			kTopBarGroupSize);
		const auto actions = _rotateVisible
			|| _shareVisible
			|| _saveVisible
			|| _drawVisible
			|| _recognizeVisible;
		_topBarSeparator = actions
			? topBarSeparatorRect(width(), _minUsedTop)
			: QRect();
	} else {
		_closeNav = _fullScreenNav = _topBarSeparator = QRect();
	}
	_closeNavOver = style::centerrect(_closeNav, overRect);
	_closeNavIcon = style::centerrect(_closeNav, st::extrasViewerClose);
	_fullScreenNavOver = style::centerrect(_fullScreenNav, overRect);
	_fullScreenNavIcon = style::centerrect(
		_fullScreenNav,
		st::extrasViewerFullScreen);

	const auto dNow = QDateTime::currentDateTime();
	const auto d = [&] {
		if (_message) {
			return ItemDateTime(_message);
		} else if (_photo) {
			return base::unixtime::parse(_photo->date());
		} else if (_document) {
			return base::unixtime::parse(_document->date);
		}
		return dNow;
	}();
	_dateText = d.isValid() ? Ui::FormatDateTime(d) : QString();
	if (_photo) {
		_dateText += QString(", DC%1").arg(_photo->getDC());
	} else if (_document) {
		_dateText += QString(", DC%1").arg(_document->getDC());
	}
	const auto destroyAt = _message ? _message->mediaDestroyAt() : TimeId();
	if (destroyAt > 0) {
		const auto left = std::max(
			destroyAt - base::unixtime::now(),
			TimeId(0));
		_dateText += u" · %1"_q.arg(tr::lng_mediaview_ttl_in(
			tr::now,
			lt_time,
			tr::lng_seconds_tiny(tr::now, lt_count, left)));
		_ttlTimer.callOnce(crl::time(1000));
	} else {
		_ttlTimer.cancel();
	}
	refreshTtlBadge(destroyAt);
	if (!_fromName.isEmpty()) {
		_fromNameLabel.setText(
			lightbox ? st::semiboldTextStyle : st::mediaviewTextStyle,
			_fromName,
			Ui::NameTextOptions());
		_nameNav = QRect(
			st::mediaviewTextLeft,
			height() - st::mediaviewTextTop,
			std::min(_fromNameLabel.maxWidth(), width() / 3),
			st::mediaviewFont->height);
		const auto separatorWidth = st::mediaviewFont->width(Ui::kQBullet);
		_separatorNav = QRect(
			st::mediaviewTextLeft
				+ _nameNav.width()
				+ st::mediaviewTextSkipHalf,
			height() - st::mediaviewTextTop,
			separatorWidth,
			st::mediaviewFont->height);
		_dateNav = QRect(
			st::mediaviewTextLeft
				+ _nameNav.width()
				+ st::mediaviewTextSkipHalf
				+ separatorWidth
				+ st::mediaviewTextSkipHalf,
			height() - st::mediaviewTextTop,
			st::mediaviewFont->width(_dateText),
			st::mediaviewFont->height);
	} else {
		_nameNav = QRect();
		_separatorNav = QRect();
		_dateNav = QRect(
			st::mediaviewTextLeft,
			height() - st::mediaviewTextTop,
			st::mediaviewFont->width(_dateText),
			st::mediaviewFont->height);
	}
	updateHeader();
	if (lightbox) {
		updateTopBarHeaderGeometry();
	} else {
		_userpicNav = QRect();
	}
	refreshNavVisibility();
	resizeCenteredControls();

	updateOver(_widget->mapFromGlobal(QCursor::pos()));
	update();
}

void OverlayWidget::resizeCenteredControls() {
	// 窗口内样式的名字和时间在顶栏，底部左右只留出翻页按钮的边距。
	const auto bottomSkip = lightboxStyle()
		? st::extrasViewerNavSkip
		: (std::max(
			_dateNav.left() + _dateNav.width(),
			_headerNav.left() + _headerNav.width())
			+ st::mediaviewCaptionMargin.width());
	_groupThumbsAvailableWidth = std::max(
		width() - 2 * bottomSkip,
		st::msgMinWidth
		+ st::mediaviewCaptionPadding.left()
		+ st::mediaviewCaptionPadding.right());
	_groupThumbsLeft = (width() - _groupThumbsAvailableWidth) / 2;
	refreshGroupThumbs();
	_groupThumbsTop = _groupThumbs ? (height() - _groupThumbs->height()) : 0;

	refreshClipControllerGeometry();
	refreshSponsoredButtonGeometry();
	refreshVoteButton();
	refreshPollVotersWidget();
	refreshVoteButtonGeometry();
	refreshPollVotersWidgetGeometry();
	refreshCaptionGeometry();
	refreshSponsoredButtonWidth();

	_pollUpdateLifetime.destroy();
	if (currentPollAnswer()) {
		const auto media = _message ? _message->media() : nullptr;
		const auto poll = media ? media->poll() : nullptr;
		if (poll && _session) {
			_session->data().pollUpdates(
			) | rpl::filter([=](not_null<PollData*> updated) {
				return updated == poll;
			}) | rpl::on_next([=] {
				refreshVoteButton();
				refreshPollVotersWidget();
				refreshVoteButtonGeometry();
				refreshPollVotersWidgetGeometry();
				refreshCaptionGeometry();
			}, _pollUpdateLifetime);
		}
	}
}

void OverlayWidget::refreshCaptionGeometry() {
	_caption.updateSkipBlock(0, 0);
	_captionShowMoreWidth = 0;
	_captionSkipBlockWidth = 0;

	const auto storiesCaptionWidth = _w
		- st::mediaviewCaptionPadding.left()
		- st::mediaviewCaptionPadding.right();
	if (_caption.isEmpty() && (!_stories || !_stories->repost())) {
		_captionRect = QRect();
		return;
	} else if (_fullScreenVideo) {
		_captionRect = QRect();
		return;
	}

	if (_groupThumbs && _groupThumbs->hiding()) {
		_groupThumbs = nullptr;
		_groupThumbsRect = QRect();
	}
	const auto captionBottom = _stories
		? (_y + _h)
		: _sponsoredButton
		? (_sponsoredButton->y() - st::mediaviewCaptionMargin.height())
		: _voteButton
		? (_voteButton->y() - st::mediaviewCaptionMargin.height())
		: _pollVotersWidget
		? (_pollVotersWidget->y() - st::mediaviewCaptionMargin.height())
		: (_streamed && _streamed->controls && !controllerOverContent())
		? (_streamed->controls->y() - st::mediaviewCaptionMargin.height())
		: _groupThumbs
		? _groupThumbsTop
		: height() - st::mediaviewCaptionMargin.height();
	const auto captionWidth = _stories
		? storiesCaptionWidth
		: std::min(
			(_groupThumbsAvailableWidth
				- st::mediaviewCaptionPadding.left()
				- st::mediaviewCaptionPadding.right()),
			_caption.maxWidth());
	const auto lineHeight = st::mediaviewCaptionStyle.font->height;
	const auto wantedHeight = _caption.countHeight(captionWidth);
	const auto maxHeight = !_stories
		? (_maxUsedHeight / 4)
		: (wantedHeight > lineHeight * Stories::kMaxShownCaptionLines)
		? (lineHeight * Stories::kCollapsedCaptionLines)
		: wantedHeight;
	const auto captionHeight = std::min(
		wantedHeight,
		(maxHeight / lineHeight) * lineHeight);
	if (_stories && captionHeight < wantedHeight) {
		const auto padding = st::storiesShowMorePadding;
		_captionShowMoreWidth = st::storiesShowMoreFont->width(
			tr::lng_stories_show_more(tr::now));
		_captionSkipBlockWidth = _captionShowMoreWidth
			+ padding.left()
			+ padding.right()
			- st::mediaviewCaptionPadding.right();
		const auto skiph = st::storiesShowMoreFont->height
			+ padding.bottom()
			- st::mediaviewCaptionPadding.bottom();
		_caption.updateSkipBlock(_captionSkipBlockWidth, skiph);
	}
	_captionRect = QRect(
		(width() - captionWidth) / 2,
		(captionBottom
			- captionHeight
			- st::mediaviewCaptionPadding.bottom()),
		captionWidth,
		captionHeight);
}

void OverlayWidget::refreshSponsoredButtonGeometry() {
	if (!_sponsoredButton) {
		return;
	}
	const auto controllerBottom = (_groupThumbs && !_fullScreenVideo)
		? _groupThumbsTop
		: height();
	const auto captionRect = captionGeometry();
	_sponsoredButton->resize(
		captionRect.width(),
		_sponsoredButton->height());
	_sponsoredButton->move(
		(width() - captionRect.width()) / 2,
		(controllerBottom // Duplicated in recountSkipTop().
			- ((_streamed && _streamed->controls)
				? (_streamed->controls->height()
					+ st::mediaviewCaptionPadding.bottom())
				: 0)
			- _sponsoredButton->height()
			- st::mediaviewCaptionMargin.height()));
	Ui::SendPendingMoveResizeEvents(_sponsoredButton.get());
}

void OverlayWidget::refreshSponsoredButtonWidth() {
	if (!_sponsoredButton) {
		return;
	}
	const auto captionWidth = captionGeometry().width();
	_sponsoredButton->resize(captionWidth, _sponsoredButton->height());
	_sponsoredButton->move(
		(width() - captionWidth) / 2,
		_sponsoredButton->y());
}

const PollAnswer *OverlayWidget::currentPollAnswer() const {
	if (!_message || !_session) {
		return nullptr;
	}
	const auto media = _message->media();
	if (!media) {
		return nullptr;
	}
	const auto poll = media->poll();
	if (!poll || (!_photo && !_document)) {
		return nullptr;
	}
	const auto current = _photo
		? WebPageCollage::Item(_photo)
		: WebPageCollage::Item(_document);
	for (const auto &answer : poll->answers) {
		const auto candidate = PollAnswerMediaItem(answer);
		if (candidate && (*candidate == current)) {
			return &answer;
		}
	}
	return nullptr;
}

void OverlayWidget::refreshVoteButton() {
	const auto answer = currentPollAnswer();
	const auto media = _message ? _message->media() : nullptr;
	const auto poll = media ? media->poll() : nullptr;
	const auto show = answer
		&& poll
		&& !answer->chosen
		&& !poll->closed()
		&& !poll->voted()
		&& poll->sendingVotes.empty();
	if (!show) {
		if (_voteButton) {
			_voteButton.destroy();
		}
		return;
	}
	if (!_voteButton) {
		_voteButton.create(
			_body,
			tr::lng_polls_submit_votes(),
			st::mediaviewVoteButton);
		const auto effect = Ui::CreateChild<QGraphicsOpacityEffect>(
			_voteButton.data());
		effect->setOpacity(_controlsOpacity.current());
		_voteButton->setGraphicsEffect(effect);
		_voteButton->setClickedCallback([=] {
			if (!_session) {
				return;
			}
			const auto current = currentPollAnswer();
			if (!current) {
				return;
			}
			_session->api().polls().sendVotes(
				_message->fullId(),
				{ current->option });
			_voteButton.destroy();
			refreshCaptionGeometry();
		});
	}
	_voteButton->show();
}

void OverlayWidget::refreshVoteButtonGeometry() {
	if (!_voteButton) {
		return;
	}
	const auto controllerBottom = (_groupThumbs && !_fullScreenVideo)
		? _groupThumbsTop
		: height();
	_voteButton->moveToLeft(
		(width() - _voteButton->width()) / 2,
		controllerBottom
			- ((_streamed && _streamed->controls)
				? (_streamed->controls->height()
					+ st::mediaviewCaptionPadding.bottom())
				: 0)
			- _voteButton->height()
			- st::mediaviewVoteButtonMargin);
}

void OverlayWidget::refreshPollVotersWidget() {
	const auto answer = currentPollAnswer();
	const auto show = answer
		&& (answer->votes > 0)
		&& !_voteButton;
	if (!show) {
		_pollVotersWidget.destroy();
		return;
	}

	_pollVotersWidget.destroy();
	_pollVotersWidget.create(_body);

	const auto effect = Ui::CreateChild<QGraphicsOpacityEffect>(
		_pollVotersWidget.data());
	effect->setOpacity(_controlsOpacity.current());
	_pollVotersWidget->setGraphicsEffect(effect);

	auto prepared = HistoryView::PrepareUserpicsInRow(
		answer->recentVoters,
		st::mediaviewPollVotersUserpics,
		3);

	const auto votesText = tr::lng_polls_votes_count(
		tr::now,
		lt_count,
		answer->votes);
	const auto &font = st::semiboldFont;
	const auto textWidth = font->width(votesText);

	const auto userpicsWidth = prepared.width;
	const auto spacing = (userpicsWidth > 0)
		? st::mediaviewPollVotersSpacing
		: 0;
	const auto &padding = st::mediaviewPollVotersPadding;
	const auto widgetWidth = padding.left()
		+ userpicsWidth
		+ spacing
		+ textWidth
		+ padding.right();
	const auto widgetHeight = st::mediaviewVoteButton.height;

	_pollVotersWidget->resize(widgetWidth, widgetHeight);

	const auto userpicSize = st::mediaviewPollVotersUserpics.size;
	const auto raw = _pollVotersWidget.data();
	raw->paintRequest() | rpl::on_next([=,
			image = std::move(prepared.image)] {
		auto p = QPainter(raw);
		auto hq = PainterHighQualityEnabler(p);

		const auto radius = st::mediaviewCaptionRadius;
		p.setPen(Qt::NoPen);
		p.setBrush(st::mediaviewCaptionBg);
		p.drawRoundedRect(raw->rect(), radius, radius);

		auto left = padding.left();

		if (!image.isNull()) {
			const auto top = (widgetHeight - userpicSize) / 2;
			p.drawImage(left, top, image);
			left += userpicsWidth + spacing;
		}

		p.setFont(font);
		p.setPen(st::mediaviewCaptionFg);
		const auto textTop = (widgetHeight + font->ascent - font->descent) / 2;
		p.drawText(left, textTop, votesText);
	}, raw->lifetime());

	_pollVotersWidget->show();
}

void OverlayWidget::refreshPollVotersWidgetGeometry() {
	if (!_pollVotersWidget) {
		return;
	}
	const auto controllerBottom = (_groupThumbs && !_fullScreenVideo)
		? _groupThumbsTop
		: height();
	_pollVotersWidget->moveToLeft(
		(width() - _pollVotersWidget->width()) / 2,
		controllerBottom
			- ((_streamed && _streamed->controls)
				? (_streamed->controls->height()
					+ st::mediaviewCaptionPadding.bottom())
				: 0)
			- _pollVotersWidget->height()
			- st::mediaviewVoteButtonMargin);
}

bool OverlayWidget::radialLoading() const {
	if (_streamed) {
		return false;
	} else if (_document) {
		return _document->loading();
	} else if (_photo) {
		return _photo->displayLoading();
	}
	return false;
}

QRect OverlayWidget::radialRect() const {
	if (_photo) {
		return _photoRadialRect;
	} else if (_document) {
		if (documentBubbleShown() && !_document->hasThumbnail()) {
			return _docIconRect;
		}
		return QRect(
			QPoint(
				_docIconRect.x() + ((_docIconRect.width() - st::radialSize.width()) / 2),
				_docIconRect.y() + ((_docIconRect.height() - st::radialSize.height()) / 2)),
			st::radialSize);
	}
	return QRect();
}

void OverlayWidget::radialStart() {
	if (radialLoading() && !_radial.animating()) {
		_radial.start(radialProgress());
		if (auto shift = radialTimeShift()) {
			_radial.update(radialProgress(), !radialLoading(), crl::now() + shift);
		}
	}
}

crl::time OverlayWidget::radialTimeShift() const {
	return _photo ? st::radialDuration : 0;
}

bool OverlayWidget::radialAnimationCallback(crl::time now) {
	if ((!_document && !_photo) || _streamed) {
		return false;
	}
	const auto wasAnimating = _radial.animating();
	const auto updated = _radial.update(
		radialProgress(),
		!radialLoading(),
		now + radialTimeShift());
	if ((wasAnimating || _radial.animating())
		&& (!anim::Disabled() || updated)) {
		update(radialRect());
	}
	const auto ready = _document && _documentMedia->loaded();
	const auto streamVideo = ready && _documentMedia->canBePlayed();
	const auto tryOpenImage = ready
		&& (_document->size < Images::kReadBytesLimit);
	if (ready && ((tryOpenImage && !_radial.animating()) || streamVideo)) {
		_streamingStartPaused = false;
		if (streamVideo) {
			redisplayContent();
		} else {
			auto &location = _document->location(true);
			if (location.accessEnable()) {
				if (_document->isTheme()
					|| QImageReader(location.name()).canRead()) {
					redisplayContent();
				}
				location.accessDisable();
			}
		}
	}
	return true;
}

void OverlayWidget::validatePhotoImage(Image *image, bool blurred) {
	if (!image) {
		return;
	} else if (!_staticContent.isNull() && (blurred || !_blurred)) {
		return;
	}
	const auto ratio = style::DevicePixelRatio();
	const auto use = BoundDisplaySize(
		flipSizeByRotation({ _width, _height }),
		kMaxDisplayImageSize / ratio) * ratio;
	setStaticContent(image->pixNoCache(
		use,
		{ .options = (blurred ? Images::Option::Blur : Images::Option()) }
	).toImage());
	_blurred = blurred;
}

void OverlayWidget::validatePhotoCurrentImage() {
	if (!_photo) {
		return;
	}
	if (_width <= 0 || _height <= 0) {
		const auto hasImage = _photoMedia->image(Data::PhotoSize::Large)
			|| _photoMedia->image(Data::PhotoSize::Thumbnail)
			|| _photoMedia->image(Data::PhotoSize::Small);
		if (hasImage && !_photoRedisplayQueued) {
			_photoRedisplayQueued = true;
			InvokeQueued(_widget, [=] {
				_photoRedisplayQueued = false;
				redisplayContent();
			});
		}
	}
	validatePhotoImage(_photoMedia->image(Data::PhotoSize::Large), false);
	validatePhotoImage(_photoMedia->image(Data::PhotoSize::Thumbnail), true);
	validatePhotoImage(_photoMedia->image(Data::PhotoSize::Small), true);
	validatePhotoImage(_photoMedia->thumbnailInline(), true);
	if (_staticContent.isNull()
		&& !_message
		&& _peer
		&& _peer->hasUserpic()) {
		if (const auto view = _peer->activeUserpicView(); view.cloud) {
			if (!view.cloud->isNull()) {
				auto image = Image(base::duplicate(*view.cloud));
				validatePhotoImage(&image, true);
			}
		}
	}
	if (_staticContent.isNull()) {
		_photoMedia->wanted(Data::PhotoSize::Small, fileOrigin());
	}
	if (_recognitionRetryOnLarge) {
		if (const auto image = _photoMedia->image(Data::PhotoSize::Large)
			; image && !image->original().isNull()) {
			tryStartTextRecognition();
		}
	}
}

void OverlayWidget::tryStartTextRecognition() {
	if (_stories
		|| !_session
		|| !Platform::TextRecognition::IsAvailable()) {
		return;
	}
	const auto forPhoto = (_photo != nullptr) && (_photoMedia != nullptr);
	const auto forDocument = !_photo
		&& _document
		&& _document->isImage()
		&& !_staticContent.isNull();
	if (!forPhoto && !forDocument) {
		return;
	}
	const auto cache = RecognitionCache();
	if (!cache) {
		return;
	}
	const auto id = RecognitionId{
		.sessionUniqueId = _session->uniqueId(),
		.photoId = forPhoto ? _photo->id : PhotoId(),
		.documentId = forDocument ? _document->id : DocumentId(),
	};
	if (const auto cached = cache->find(id); cached != cache->end()) {
		_recognitionRetryOnLarge = false;
		const auto changed = (_recognitionResult.success != cached->second.success)
			|| (_recognitionResult.items.size() != cached->second.items.size());
		refreshRecognitionResult();
		if (changed) {
			updateControls();
		}
		return;
	}
	if (_recognitionPendingSessionUniqueId == id.sessionUniqueId
		&& _recognitionPendingPhotoId == id.photoId
		&& _recognitionPendingDocumentId == id.documentId) {
		_recognitionRetryOnLarge = false;
		return;
	}
	auto original = QImage();
	auto recognizeSize = QSize();
	if (forPhoto) {
		_photoMedia->wanted(Data::PhotoSize::Large, fileOrigin());
		if (const auto image = _photoMedia->image(Data::PhotoSize::Large)) {
			original = image->original();
		}
	} else {
		const auto ratio = style::DevicePixelRatio();
		const auto percent = style::Scale();
		const auto target = QSize(
			(_staticContent.width() * 100) / (ratio * percent),
			(_staticContent.height() * 100) / (ratio * percent));
		original = _staticContent;
		if (!target.isEmpty() && target != original.size()) {
			recognizeSize = target;
		}
	}
	if (original.isNull()) {
		_recognitionRetryOnLarge = true;
		return;
	}
	_recognitionRetryOnLarge = false;
	_recognitionPendingSessionUniqueId = id.sessionUniqueId;
	_recognitionPendingPhotoId = id.photoId;
	_recognitionPendingDocumentId = id.documentId;
	const auto weak = base::make_weak(_widget);
	crl::async([=] {
		const auto input = recognizeSize.isEmpty()
			? original
			: original.scaled(
				recognizeSize,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation);
		auto result = Platform::TextRecognition::RecognizeText(input);
		crl::on_main(weak, [=, result = std::move(result)]() mutable {
			const auto cache = RecognitionCache();
			if (!cache) {
				return;
			}
			const auto pendingMatches = (_recognitionPendingSessionUniqueId
				== id.sessionUniqueId)
				&& (_recognitionPendingPhotoId == id.photoId)
				&& (_recognitionPendingDocumentId == id.documentId);
			if (pendingMatches) {
				_recognitionPendingSessionUniqueId = 0;
				_recognitionPendingPhotoId = 0;
				_recognitionPendingDocumentId = 0;
			}
			(*cache)[id] = std::move(result);
			const auto stillSame = _session
				&& (_session->uniqueId() == id.sessionUniqueId)
				&& (id.photoId
					? (_photo && _photo->id == id.photoId)
					: (_document && _document->id == id.documentId));
			if (!stillSame) {
				return;
			}
			refreshRecognitionResult();
			updateControls();
		});
	});
}

void OverlayWidget::refreshRecognitionResult() {
	const auto cache = RecognitionCache();
	if (_stories || !cache || !_session || (!_photo && !_document)) {
		return;
	}
	const auto id = RecognitionId{
		.sessionUniqueId = _session->uniqueId(),
		.photoId = _photo ? _photo->id : PhotoId(),
		.documentId = _photo ? DocumentId() : _document->id,
	};
	const auto cached = cache->find(id);
	if (cached == cache->end()) {
		return;
	}
	_recognitionResult = ScaleRecognitionResult(
		cached->second,
		_staticContent.size() / style::DevicePixelRatio());
	_recognition.setSources(&_recognitionResult, &_staticContent);
}

Ui::GL::ChosenRenderer OverlayWidget::chooseRenderer(
		Ui::GL::Backend backend) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	if (backend == Ui::GL::Backend::QRhi) {
		_opengl = true;
		return {
			.renderer = std::make_unique<RendererRhi>(this),
			.backend = Ui::GL::Backend::QRhi,
		};
	}
#endif // Qt >= 6.7 && !DESKTOP_APP_DISABLE_PRIVATE_QT_API
	_opengl = (backend == Ui::GL::Backend::OpenGL);
	return {
		.renderer = (_opengl
			? std::unique_ptr<Ui::GL::Renderer>(
				std::make_unique<RendererGL>(this))
			: std::make_unique<RendererSW>(this)),
		.backend = backend,
	};
}

void OverlayWidget::paint(not_null<Renderer*> renderer) {
	renderer->paintBackground();
	if (contentShown()) {
		if (videoShown()) {
			renderer->paintTransformedVideoFrame(contentGeometry());
			if (_streamed->instance.player().ready()) {
				_streamed->instance.markFrameShown();
				if (_stories) {
					_stories->ready();
				}
			}
		} else {
			validatePhotoCurrentImage();
			if (_stories && !_blurred) {
				_stories->ready();
			}
			const auto fillTransparentBackground = (!_document
				|| (!_document->sticker() && !_document->isVideoMessage()))
				&& _staticContentTransparent;
			renderer->paintTransformedStaticContent(
				_translation->image(_photo ? _flip : Qt::Orientations()),
				contentGeometry(),
				_staticContentTransparent,
				fillTransparentBackground);
		}
		paintRadialLoading(renderer);
		if (_stories) {
			using namespace Stories;
			const auto paint = [&](const SiblingView &view, int index) {
				renderer->paintTransformedStaticContent(
					view.image,
					storiesContentGeometry(view.layout, view.scale),
					false, // semi-transparent
					false, // fill transparent background
					index);
				const auto base = (index - 1) * 2;
				const auto userpicSize = view.userpic.size()
					/ view.userpic.devicePixelRatio();
				renderer->paintStoriesSiblingPart(
					base,
					view.userpic,
					QRect(view.userpicPosition, userpicSize));
				const auto nameSize = view.name.size()
					/ view.name.devicePixelRatio();
				renderer->paintStoriesSiblingPart(
					base + 1,
					view.name,
					QRect(view.namePosition, nameSize),
					view.nameOpacity);
			};
			if (const auto left = _stories->sibling(SiblingType::Left)) {
				paint(left, kLeftSiblingTextureIndex);
			}
			if (const auto right = _stories->sibling(SiblingType::Right)) {
				paint(right, kRightSiblingTextureIndex);
			}
		}
	} else if (_stories) {
		if (_videoStream) {
			renderer->paintVideoStream();
		} else {
			// Unsupported story.
		}
	} else if (_themePreviewShown) {
		renderer->paintThemePreview(_themePreviewRect);
	} else if (documentBubbleShown() && !_docRect.isEmpty()) {
		renderer->paintDocumentBubble(_docRect, _docIconRect);
	}
	if (isSaveMsgShown()) {
		renderer->paintSaveMsg(_saveMsg);
	}
	if (isChapterShown()) {
		renderer->paintChapter(_chapterRect);
	}
	if (isSpeedBoostShown()) {
		renderer->paintSpeedBoost(_speedBoostRect);
	}

	// 开合动画后段才显示控件，避免控件先于画面出现。
	const auto shown = std::clamp(
		(shownProgress() - kShowControlsFrom) / (1. - kShowControlsFrom),
		0.,
		1.);
	const auto opacity = _fullScreenVideo
		? 0.
		: (_controlsOpacity.current() * shown);
	if (opacity > 0) {
		paintControls(renderer, opacity);
		if (!_stories) {
			renderer->paintFooter(footerGeometry(), opacity);
		}
		if (!_stories && !_caption.isEmpty()) {
			renderer->paintCaption(captionGeometry(), opacity);
		}
		if (_groupThumbs) {
			renderer->paintGroupThumbs(
				QRect(
					_groupThumbsLeft,
					_groupThumbsTop,
					width() - 2 * _groupThumbsLeft,
					_groupThumbs->height()),
				opacity);
		}
	}
	checkGroupThumbsAnimation();
	const auto radius = _embeddedHost
		? 0.
		: _viewerHost
		? hostCornerRadius()
		: float64(_window->manualRoundingRadius());
	if (radius > 0.) {
		renderer->paintRoundedCorners(radius);
	}
}

void OverlayWidget::checkGroupThumbsAnimation() {
	if (_groupThumbs
		&& (!_streamed || _streamed->instance.player().ready())) {
		_groupThumbs->checkForAnimationStart();
	}
}

void OverlayWidget::paintRadialLoading(not_null<Renderer*> renderer) {
	const auto radial = _radial.animating();
	if (_streamed) {
		if (!_streamed->instance.waitingShown()) {
			return;
		}
	} else if (!radial && (!_document || _documentMedia->loaded())) {
		return;
	}

	const auto radialOpacity = radial ? _radial.opacity() : 0.;
	const auto inner = radialRect();
	Assert(!inner.isEmpty());

	renderer->paintRadialLoading(inner, radial, radialOpacity);
}

void OverlayWidget::paintRadialLoadingContent(
		Painter &p,
		QRect inner,
		bool radial,
		float64 radialOpacity) const {
	const auto arc = inner.marginsRemoved(QMargins(
		st::radialLine,
		st::radialLine,
		st::radialLine,
		st::radialLine));
	const auto genericFile = _document && documentBubbleShown()
		&& !_document->hasThumbnail();
	const auto fileColors = genericFile
		? Ui::FilePreviewPalette(Layout::DocumentGenericPreview::Create(_document),
			st::mediaviewFileBg->c)
		: Ui::MediaButtonPalette(st::radialFg->c, st::radialBg->c, true);
	const auto paintBg = [&](float64 opacity, QBrush brush) {
		p.setOpacity(opacity);
		const auto colors = genericFile ? fileColors
			: Ui::MediaButtonPalette(st::radialFg->c, brush.color(), true);
		Ui::PaintMediaButtonSurface(p, inner, colors, false, genericFile
			? Ui::MediaButtonShape::RoundedRect
			: Ui::MediaButtonShape::Circle);
		p.setOpacity(1.);
	};

	if (_streamed) {
		paintBg(
			_streamed->instance.waitingOpacity(),
			st::radialBg);
		Ui::InfiniteRadialAnimation::Draw(
			p,
			_streamed->instance.waitingState(),
			arc.topLeft(),
			arc.size(),
			width(),
			st::radialFg,
			st::radialLine);
		return;
	}
	if (_photo) {
		paintBg(radialOpacity, st::radialBg);
	} else {
		const auto o = overLevel(Over::Icon);
		paintBg(
			_documentMedia->loaded() ? radialOpacity : 1.,
			anim::brush(st::msgDateImgBg, st::msgDateImgBgOver, o));

		const auto icon = [&]() -> const style::icon * {
			if (radial || _document->loading()) {
				return &st::historyFileThumbCancel;
			}
			return &st::historyFileThumbDownload;
		}();
		if (icon) {
			icon->paintInCenter(p, inner, fileColors.foreground);
		}
	}
	if (radial) {
		p.setOpacity(1);
		Ui::PaintMediaProgressArc(p, arc, _radial, st::radialLine, fileColors.foreground);
	}
}

void OverlayWidget::paintThemePreviewContent(
		Painter &p,
		QRect outer,
		QRect clip) {
	const auto fill = outer.intersected(clip);
	if (!fill.isEmpty()) {
		if (_themePreview) {
			p.drawImage(
				outer.topLeft(),
				_themePreview->preview);
		} else {
			p.fillRect(fill, st::themePreviewBg);
			p.setFont(st::themePreviewLoadingFont);
			p.setPen(st::themePreviewLoadingFg);
			p.drawText(
				outer,
				(_themePreviewId
					? tr::lng_theme_preview_generating(tr::now)
					: tr::lng_theme_preview_invalid(tr::now)),
				QTextOption(style::al_center));
		}
	}

	const auto fillOverlay = [&](QRect fill) {
		const auto clipped = fill.intersected(clip);
		if (!clipped.isEmpty()) {
			p.setOpacity(st::themePreviewOverlayOpacity);
			p.fillRect(clipped, st::themePreviewBg);
			p.setOpacity(1.);
		}
	};
	auto titleRect = QRect(
		outer.x(),
		outer.y(),
		outer.width(),
		st::themePreviewMargin.top());
	if (titleRect.x() < 0) {
		titleRect = QRect(
			0,
			outer.y(),
			width(),
			st::themePreviewMargin.top());
	}
	if (titleRect.y() < 0) {
		titleRect.moveTop(0);
		fillOverlay(titleRect);
	}
	titleRect = titleRect.marginsRemoved(QMargins(
		st::themePreviewMargin.left(),
		st::themePreviewTitleTop,
		st::themePreviewMargin.right(),
		(titleRect.height()
			- st::themePreviewTitleTop
			- st::themePreviewTitleFont->height)));
	if (titleRect.intersects(clip)) {
		p.setFont(st::themePreviewTitleFont);
		p.setPen(st::themePreviewTitleFg);
		const auto title = _themeCloudData.title.isEmpty()
			? tr::lng_theme_preview_title(tr::now)
			: _themeCloudData.title;
		const auto elided = st::themePreviewTitleFont->elided(
			title,
			titleRect.width());
		p.drawTextLeft(titleRect.x(), titleRect.y(), width(), elided);
	}

	auto buttonsRect = QRect(
		outer.x(),
		outer.y() + outer.height() - st::themePreviewMargin.bottom(),
		outer.width(),
		st::themePreviewMargin.bottom());
	if (buttonsRect.y() + buttonsRect.height() > height()) {
		buttonsRect.moveTop(height() - buttonsRect.height());
		fillOverlay(buttonsRect);
	}
	if (_themeShare && _themeCloudData.usersCount > 0) {
		p.setFont(st::boxTextFont);
		p.setPen(st::windowSubTextFg);
		const auto left = outer.x()
			+ (_themeShare->x() - _themePreviewRect.x())
			+ _themeShare->width()
			- (st::themePreviewCancelButton.width / 2);
		const auto baseline = outer.y()
			+ (_themeShare->y() - _themePreviewRect.y())
			+ st::themePreviewCancelButton.padding.top()
			+ st::themePreviewCancelButton.textTop
			+ st::themePreviewCancelButton.style.font->ascent;
		p.drawText(
			left,
			baseline,
			tr::lng_theme_preview_users(
				tr::now,
				lt_count,
				_themeCloudData.usersCount));
	}
}

void OverlayWidget::paintDocumentBubbleContent(
		Painter &p,
		QRect outer,
		QRect icon,
		QRect clip) const {
	p.fillRect(outer, st::mediaviewFileBg);
	if (icon.intersects(clip)) {
		if (!_document || !_document->hasThumbnail()) {
			const auto preview = Layout::DocumentGenericPreview::Create(_document);
			const auto radial = _radial.animating();
			const auto opacity = radial ? _radial.opacity() : 0.;
			if (!_document || _documentMedia->loaded()) {
				Ui::PaintFilePreview(p, icon, preview, 1. - opacity);
			}
		} else if (const auto thumbnail = _documentMedia->thumbnail()) {
			int32 rf(style::DevicePixelRatio());
			p.drawPixmap(icon.topLeft(), thumbnail->pix(_docThumbw), QRect(_docThumbx * rf, _docThumby * rf, st::mediaviewFileIconSize * rf, st::mediaviewFileIconSize * rf));
		}
	}
	if (!icon.contains(clip)) {
		p.setPen(st::mediaviewFileNameFg);
		p.setFont(st::mediaviewFileNameFont);
		p.drawTextLeft(outer.x() + 2 * st::mediaviewFilePadding + st::mediaviewFileIconSize, outer.y() + st::mediaviewFilePadding + st::mediaviewFileNameTop, width(), _docName, _docNameWidth);

		p.setPen(st::mediaviewFileSizeFg);
		p.setFont(st::mediaviewFont);
		p.drawTextLeft(outer.x() + 2 * st::mediaviewFilePadding + st::mediaviewFileIconSize, outer.y() + st::mediaviewFilePadding + st::mediaviewFileSizeTop, width(), _docSize, _docSizeWidth);
	}
}

void OverlayWidget::paintSaveMsgContent(
		Painter &p,
		QRect outer,
		QRect clip) {
	p.setOpacity(_saveMsgAnimation.value(1.));
	Ui::FillRoundRect(p, outer, st::mediaviewSaveMsgBg, Ui::MediaviewSaveCorners);
	st::mediaviewSaveMsgCheck.paint(p, outer.topLeft() + st::mediaviewSaveMsgCheckPos, width());

	p.setPen(st::mediaviewSaveMsgFg);
	_saveMsgText.draw(p, {
		.position = QPoint(
			outer.x() + st::mediaviewSaveMsgPadding.left(),
			outer.y() + st::mediaviewSaveMsgPadding.top()),
		.availableWidth = outer.width() - st::mediaviewSaveMsgPadding.left() - st::mediaviewSaveMsgPadding.right(),
		.palette = &st::mediaviewTextPalette,
	});
	p.setOpacity(1);
}

void OverlayWidget::showChapterIndicator(
		const QString &name,
		int direction) {
	if (name.isEmpty()) {
		return;
	}
	_chapterText = name;

	const auto font = st::mediaviewChapterFont;
	const auto padding = st::mediaviewChapterPadding;
	const auto arrowSpace = st::mediaviewChapterArrowWidth
		+ st::mediaviewChapterArrowGap;
	const auto textWidth = font->width(_chapterText);
	const auto w = padding.left()
		+ arrowSpace
		+ textWidth
		+ arrowSpace
		+ padding.right();
	const auto h = rect::m::sum::v(padding) + font->height;
	_chapterRect = QRect(
		(width() - w) / 2,
		_minUsedTop + (_maxUsedHeight - h) / 2,
		w,
		h);

	if (isChapterShown()) {
		_chapterTimer.callOnce(st::mediaviewChapterShown);
	} else {
		const auto callback = [=](float64 value) {
			updateChapter();
			if (!_chapterAnimation.animating()) {
				_chapterTimer.callOnce(st::mediaviewChapterShown);
			}
		};
		_chapterAnimation.start(
			callback,
			0.,
			1.,
			st::mediaviewChapterShowing);
	}

	_chapterArrows.erase(
		ranges::remove_if(
			_chapterArrows,
			[&](const auto &a) {
				return !a->animation.animating()
					|| (a->direction != direction);
			}),
		_chapterArrows.end());
	auto arrow = std::make_unique<ChapterArrow>();
	arrow->direction = direction;
	arrow->animation.start(
		[=] { updateChapter(); },
		0.,
		1.,
		st::mediaviewChapterArrowSlide
			+ st::mediaviewChapterArrowPause
			+ st::mediaviewChapterArrowFade);
	_chapterArrows.push_back(std::move(arrow));
	updateChapter();
}

void OverlayWidget::paintChapterContent(
		Painter &p,
		QRect outer,
		QRect clip) {
	const auto opacity = _chapterAnimation.value(1.);
	p.setOpacity(opacity);
	Ui::FillRoundRect(
		p,
		outer,
		st::mediaviewSaveMsgBg,
		Ui::MediaviewSaveCorners);

	const auto font = st::mediaviewChapterFont;
	const auto padding = st::mediaviewChapterPadding;
	const auto arrowSize = st::mediaviewChapterArrowSize;
	const auto arrowWidth = st::mediaviewChapterArrowWidth;
	const auto arrowGap = st::mediaviewChapterArrowGap;
	const auto textX = outer.x()
		+ padding.left()
		+ arrowWidth
		+ arrowGap;
	const auto textY = outer.y() + padding.top();

	p.setFont(font);
	p.setPen(st::mediaviewSaveMsgFg);
	p.drawText(textX, textY + font->ascent, _chapterText);

	const auto cy = outer.y() + outer.height() / 2.;
	const auto halfH = arrowSize / 2.;
	const auto totalDuration = float64(st::mediaviewChapterArrowSlide
		+ st::mediaviewChapterArrowPause
		+ st::mediaviewChapterArrowFade);
	const auto slideEnd = st::mediaviewChapterArrowSlide / totalDuration;
	const auto fadeStart = 1. - st::mediaviewChapterArrowFade / totalDuration;
	auto hq = PainterHighQualityEnabler(p);
	auto pen = QPen(st::mediaviewSaveMsgFg->c);
	pen.setWidthF(st::lineWidth * 1.5);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	for (const auto &arrow : _chapterArrows) {
		if (!arrow->animation.animating()) {
			continue;
		}
		const auto progress = arrow->animation.value(1.);
		const auto slideProgress = std::min(progress / slideEnd, 1.);
		const auto shift = st::mediaviewChapterArrowShift * slideProgress;
		const auto arrowOpacity = (progress <= fadeStart)
			? slideProgress
			: (1. - progress) / (1. - fadeStart);
		p.setOpacity(opacity * arrowOpacity);
		auto path = QPainterPath();
		if (arrow->direction > 0) {
			const auto ax = outer.x()
				+ outer.width()
				- padding.right()
				- arrowGap
				- arrowWidth
				+ shift;
			path.moveTo(ax, cy - halfH);
			path.lineTo(ax + arrowWidth, cy);
			path.lineTo(ax, cy + halfH);
		} else {
			const auto ax = outer.x()
				+ padding.left()
				+ arrowGap
				+ arrowWidth
				- shift;
			path.moveTo(ax, cy - halfH);
			path.lineTo(ax - arrowWidth, cy);
			path.lineTo(ax, cy + halfH);
		}
		p.drawPath(path);
	}
	p.setOpacity(1);
}

bool OverlayWidget::isChapterShown() const {
	return _chapterAnimation.animating() || _chapterTimer.isActive();
}

void OverlayWidget::updateChapter() {
	update(_chapterRect);
}

void OverlayWidget::startSpeedBoost() {
	if (_speedBoostActive || !_streamed || _stories) {
		return;
	}
	if (_speedBoostFromMouse && _down != Over::Video) {
		return;
	}
	_speedBoostActive = true;
	_speedBoostSavedSpeed = _streamed->instance.speed();
	_speedBoostSpeed = 2.0;
	_speedBoostPhase = 0.;
	_speedBoostLastFrame = crl::now();
	_streamed->instance.setSpeed(_speedBoostSpeed);
	_speedBoostHoldTimer.cancel();

	updateSpeedBoostRect();
	_speedBoostAnimation.start(
		[=] { updateSpeedBoost(); },
		0.,
		1.,
		st::mediaviewSpeedBoostShowing);
	_speedBoostTicker.start();
}

void OverlayWidget::stopSpeedBoost() {
	if (!_speedBoostActive) {
		return;
	}
	_speedBoostActive = false;
	_speedBoostFromMouse = false;
	_speedBoostHoldTimer.cancel();
	if (_streamed) {
		_streamed->instance.setSpeed(_speedBoostSavedSpeed);
	}
	_speedBoostAnimation.start(
		[=] { updateSpeedBoost(); },
		1.,
		0.,
		st::mediaviewSpeedBoostHiding);
}

void OverlayWidget::updateSpeedBoostRect() {
	const auto was = _speedBoostRect;
	const auto font = st::mediaviewSpeedBoostFont;
	const auto padding = st::mediaviewSpeedBoostPadding;
	const auto maxText
		= QString::fromUtf8("%1\xC3\x97").arg(kSpeedMax, 0, 'f', 1);
	const auto arrowStep = std::max(
		1,
		st::mediaviewSpeedBoostArrowWidth
			+ st::mediaviewSpeedBoostArrowGap
			- st::mediaviewSpeedBoostArrowOverlap);
	const auto arrowSpace = st::mediaviewSpeedBoostArrowWidth
		+ arrowStep
		+ st::mediaviewSpeedBoostTextRight;
	const auto w = padding.left()
		+ font->width(maxText)
		+ arrowSpace
		+ padding.right();
	const auto h = rect::m::sum::v(padding) + font->height;
	_speedBoostRect = QRect(
		(width() - w) / 2,
		_minUsedTop + st::mediaviewSpeedBoostTop,
		w,
		h);
	if (was != _speedBoostRect && !was.isEmpty()) {
		update(was);
	}
}

void OverlayWidget::paintSpeedBoostContent(
		Painter &p,
		QRect outer,
		QRect clip) {
	const auto opacity = _speedBoostAnimation.value(
		_speedBoostActive ? 1. : 0.);
	if (opacity <= 0.) {
		return;
	}

	const auto scale = 0.6 + 0.4 * opacity;
	p.save();
	p.translate(rect::center(outer));
	p.scale(scale, scale);
	p.translate(-rect::center(outer));

	p.setOpacity(opacity);
	Ui::FillRoundRect(
		p,
		outer,
		st::mediaviewSaveMsgBg,
		Ui::MediaviewSaveCorners);

	const auto font = st::mediaviewSpeedBoostFont;
	const auto padding = st::mediaviewSpeedBoostPadding;
	const auto text
		= QString::fromUtf8("%1\xC3\x97").arg(_speedBoostSpeed, 0, 'f', 1);
	const auto arrowWidth = st::mediaviewSpeedBoostArrowWidth;
	const auto arrowHeight = st::mediaviewSpeedBoostArrowHeight;
	const auto arrowGap = st::mediaviewSpeedBoostArrowGap;
	const auto arrowRound = style::ConvertFloatScale(1.5);
	const auto arrowStep = std::max(
		1,
		arrowWidth + arrowGap - st::mediaviewSpeedBoostArrowOverlap);
	const auto arrowsWidth = arrowWidth + arrowStep;
	const auto innerArrowWidth = arrowWidth - arrowRound * 2.;
	const auto innerArrowHeight = arrowHeight - arrowRound * 2.;
	const auto innerHalfH = innerArrowHeight / 2.;
	const auto textRight = st::mediaviewSpeedBoostTextRight;
	const auto textWidth = font->width(text);
	const auto contentWidth = textWidth + textRight + arrowsWidth;
	const auto contentX = outer.x()
		+ (outer.width() - contentWidth) / 2.;
	const auto textY = outer.y() + padding.top();
	p.setFont(font);
	p.setPen(st::mediaviewSaveMsgFg);
	p.drawText(int(contentX), textY + font->ascent, text);

	const auto cy = outer.y() + outer.height() / 2.;
	const auto arrowsX = contentX + textWidth + textRight;
	const auto now = crl::now();
	const auto dt = std::min(
		0.016,
		(now - _speedBoostLastFrame) / 1000.);
	_speedBoostLastFrame = now;
	_speedBoostPhase += dt * 1.5 * std::min(_speedBoostSpeed, 4.);

	auto hq = PainterHighQualityEnabler(p);
	auto stroker = QPainterPathStroker();
	if (arrowRound > 0.) {
		stroker.setWidth(arrowRound * 2.);
		stroker.setCapStyle(Qt::RoundCap);
		stroker.setJoinStyle(Qt::RoundJoin);
	}
	p.setPen(Qt::NoPen);
	for (auto i = 0; i < 2; ++i) {
		const auto phase = _speedBoostPhase + i * 0.17;
		const auto pulse = std::sin(phase * M_PI) / 2. + 0.5;
		const auto alpha = opacity * (0.2 + 0.75 * pulse);
		p.setBrush(anim::with_alpha(st::mediaviewSaveMsgFg->c, alpha));
		const auto ax = arrowsX + i * arrowStep;
		auto path = QPainterPath();
		path.moveTo(ax + arrowRound, cy - innerHalfH);
		path.lineTo(ax + arrowRound + innerArrowWidth, cy);
		path.lineTo(ax + arrowRound, cy + innerHalfH);
		path.closeSubpath();
		if (arrowRound > 0.) {
			path = path.united(stroker.createStroke(path));
		}
		p.drawPath(path);
	}
	p.restore();
	p.setOpacity(1);
}

bool OverlayWidget::isSpeedBoostShown() const {
	return _speedBoostActive || _speedBoostAnimation.animating();
}

void OverlayWidget::updateSpeedBoost() {
	update(_speedBoostRect);
}

bool OverlayWidget::saveControlLocked() const {
	const auto story = _stories ? _stories->story() : nullptr;
	return story
		&& story->canDownloadIfPremium()
		&& !story->canDownloadChecked();
}

void OverlayWidget::paintControls(
		not_null<Renderer*> renderer,
		float64 opacity) {
	struct Control {
		Over state = Over::None;
		bool visible = false;
		const QRect &over;
		const QRect &inner;
		const style::icon &icon;
		bool nonbright = false;
	};
	// When adding / removing controls please update RendererGL.
	const Control controls[] = {
		{
			Over::Left,
			_leftNavVisible,
			_leftNavOver,
			_leftNavIcon,
			_stories ? st::storiesLeft : st::mediaviewLeft,
			true },
		{
			Over::Right,
			_rightNavVisible,
			_rightNavOver,
			_rightNavIcon,
			_stories ? st::storiesRight : st::mediaviewRight,
			true },
		{
			Over::Save,
			_saveVisible,
			_saveNavOver,
			_saveNavIcon,
			(saveControlLocked()
				? st::mediaviewSaveLocked
				: st::mediaviewSave) },
		{
			Over::Share,
			_shareVisible,
			_shareNavOver,
			_shareNavIcon,
			st::mediaviewShare },
		{
			Over::Rotate,
			_rotateVisible,
			_rotateNavOver,
			_rotateNavIcon,
			st::mediaviewRotate },
		{
			Over::More,
			true,
			_moreNavOver,
			_moreNavIcon,
			st::mediaviewMore },
		{
			Over::Draw,
			_drawVisible,
			_drawNavOver,
			_drawNavIcon,
			st::mediaviewDraw },
		{
			Over::Recognize,
			_recognizeVisible,
			_recognizeNavOver,
			_recognizeNavIcon,
			st::mediaviewRecognize },
		{
			Over::FullScreen,
			lightboxStyle() && !_embeddedHost,
			_fullScreenNavOver,
			_fullScreenNavIcon,
			(_fullscreen
				? st::extrasViewerFullScreenOut
				: st::extrasViewerFullScreen) },
		{
			Over::Close,
			lightboxStyle(),
			_closeNavOver,
			_closeNavIcon,
			st::extrasViewerClose },
	};

	renderer->paintControlsStart();
	const auto lightboxNav = lightboxStyle() && !_stories;
	for (const auto &control : controls) {
		if (!control.visible) {
			continue;
		}
		const auto progress = overLevel(control.state);
		const auto nav = lightboxNav
			&& (control.state == Over::Left || control.state == Over::Right);
		const auto bg = nav
			? (kLightboxNavIdleLevel
				+ (kLightboxNavOverLevel - kLightboxNavIdleLevel) * progress)
			: progress;
		const auto icon = controlOpacity(progress, control.nonbright);
		renderer->paintControl(
			control.state,
			control.over,
			bg * opacity,
			control.inner,
			icon * opacity,
			control.icon);
	}
	if (!_topBarSeparator.isEmpty()) {
		renderer->paintTopBarSeparator(
			_topBarSeparator,
			kTopBarSeparatorOpacity * opacity);
	}
}

float64 OverlayWidget::controlOpacity(
		float64 progress,
		bool nonbright) const {
	if (nonbright && _stories) {
		return progress * kStoriesNavOverOpacity
			+ (1. - progress) * kStoriesNavOpacity;
	}
	const auto normal = (_windowed || lightboxStyle())
		? kNormalIconOpacity
		: kMaximizedIconOpacity;
	return progress + (1. - progress) * normal;
}

void OverlayWidget::paintFooterContent(
		Painter &p,
		QRect outer,
		QRect clip,
		float64 opacity) {
	if (lightboxStyle()) {
		paintTopBarHeaderContent(p, outer, clip, opacity);
		return;
	}
	p.setPen(st::mediaviewControlFg);
	p.setFont(st::mediaviewThickFont);

	// header
	const auto shift = outer.topLeft() - footerGeometry().topLeft();
	const auto header = _headerNav.translated(shift);
	const auto name = _nameNav.translated(shift);
	const auto date = _dateNav.translated(shift);
	if (header.intersects(clip)) {
		auto o = _headerHasLink ? overLevel(Over::Header) : 0;
		p.setOpacity(controlOpacity(o) * opacity);
		p.drawText(header.left(), header.top() + st::mediaviewThickFont->ascent, _headerText);

		if (o > 0) {
			p.setOpacity(o * opacity);
			p.drawLine(header.left(), header.top() + st::mediaviewThickFont->ascent + 1, header.right(), header.top() + st::mediaviewThickFont->ascent + 1);
		}
	}

	p.setFont(st::mediaviewFont);

	// name
	if (_nameNav.isValid() && name.intersects(clip)) {
		float64 o = _from ? overLevel(Over::Name) : 0.;
		p.setOpacity(controlOpacity(o) * opacity);
		_fromNameLabel.drawElided(p, name.left(), name.top(), name.width());

		if (o > 0) {
			p.setOpacity(o * opacity);
			p.drawLine(name.left(), name.top() + st::mediaviewFont->ascent + 1, name.right(), name.top() + st::mediaviewFont->ascent + 1);
		}
	}

	// separator
	if (_separatorNav.isValid()) {
		const auto separator = _separatorNav.translated(shift);
		if (separator.intersects(clip)) {
			p.setOpacity(controlOpacity(0.) * opacity);
			p.drawText(
				separator.left(),
				separator.top() + st::mediaviewFont->ascent,
				Ui::kQBullet);
		}
	}

	// date
	if (date.intersects(clip)) {
		float64 o = overLevel(Over::Date);
		p.setOpacity(controlOpacity(o) * opacity);
		p.drawText(date.left(), date.top() + st::mediaviewFont->ascent, _dateText);

		if (o > 0) {
			p.setOpacity(o * opacity);
			p.drawLine(date.left(), date.top() + st::mediaviewFont->ascent + 1, date.right(), date.top() + st::mediaviewFont->ascent + 1);
		}
	}
}

QRect OverlayWidget::footerGeometry() const {
	return _headerNav.united(_nameNav).united(_separatorNav).united(_dateNav)
		.united(_userpicNav);
}

void OverlayWidget::updateTopBarHeaderGeometry() {
	// 文字最多排到最左侧可见按钮之前。
	auto right = _fullScreenNav.x();
	const auto take = [&](bool visible, const QRect &rect) {
		if (visible) {
			right = std::min(right, rect.x());
		}
	};
	take(_rotateVisible, _rotateNav);
	take(_shareVisible, _shareNav);
	take(_saveVisible, _saveNav);
	take(_drawVisible, _drawNav);
	take(_recognizeVisible, _recognizeNav);
	const auto hidden = _message
		? _message->originalHiddenSenderInfo()
		: nullptr;
	const auto header = ExtrasFeatures::MediaViewer::layoutTopBarHeader({
		.top = _minUsedTop,
		.right = right - st::extrasViewerUserpicSkip,
		.userpic = (_from != nullptr) || (hidden != nullptr),
		.nameWidth = _fromName.isEmpty() ? 0 : _fromNameLabel.maxWidth(),
		.date = _dateText,
		.header = _headerText,
	});
	_userpicNav = header.userpic;
	_nameNav = header.name;
	_dateNav = header.date;
	_separatorNav = header.separator;
	_headerNav = header.header;
	_headerText = header.headerText;
}

void OverlayWidget::paintTopBarHeaderContent(
		Painter &p,
		QRect outer,
		QRect clip,
		float64 opacity) {
	const auto shift = outer.topLeft() - footerGeometry().topLeft();
	const auto userpic = _userpicNav.translated(shift);
	if (!_userpicNav.isEmpty() && userpic.intersects(clip)) {
		p.setOpacity(opacity);
		const auto size = userpic.width();
		const auto hidden = _message
			? _message->originalHiddenSenderInfo()
			: nullptr;
		if (_from) {
			_from->paintUserpic(
				p,
				_fromUserpicView,
				userpic.x(),
				userpic.y(),
				size);
		} else if (hidden && hidden->customUserpic.empty()) {
			hidden->emptyUserpic.paintCircle(
				p,
				userpic.x(),
				userpic.y(),
				outer.width(),
				size);
		} else if (hidden && !hidden->paintCustomUserpic(
				p,
				_fromUserpicView,
				userpic.x(),
				userpic.y(),
				outer.width(),
				size)) {
			hidden->customUserpic.load(
				&_message->history()->session(),
				_message->fullId());
		}
	}
	p.setPen(st::mediaviewControlFg);
	const auto underline = [&](QRect rect, int ascent, float64 over) {
		if (over > 0) {
			p.setOpacity(over * opacity);
			const auto y = rect.top() + ascent + 1;
			p.drawLine(rect.left(), y, rect.right(), y);
		}
	};
	const auto name = _nameNav.translated(shift);
	if (!_nameNav.isEmpty() && name.intersects(clip)) {
		p.setOpacity(opacity);
		_fromNameLabel.drawElided(p, name.left(), name.top(), name.width());
		underline(
			name,
			st::semiboldFont->ascent,
			_from ? overLevel(Over::Name) : 0.);
	}

	const auto &font = st::extrasViewerDateFont;
	p.setFont(font);
	const auto secondary = [&](float64 over) {
		return (kTopBarSecondaryOpacity
			+ (1. - kTopBarSecondaryOpacity) * over) * opacity;
	};
	const auto paintText = [&](QRect rect, const QString &text, Over state) {
		const auto shifted = rect.translated(shift);
		if (rect.isEmpty() || !shifted.intersects(clip)) {
			return;
		}
		const auto over = (state != Over::None) ? overLevel(state) : 0.;
		p.setOpacity(secondary(over));
		p.drawText(
			shifted.left(),
			shifted.top() + font->ascent,
			font->elided(text, shifted.width()));
		underline(shifted, font->ascent, over);
	};
	paintText(_dateNav, _dateText, Over::Date);
	paintText(_separatorNav, Ui::kQBullet, Over::None);
	paintText(
		_headerNav,
		_headerText,
		_headerHasLink ? Over::Header : Over::None);
}

bool OverlayWidget::topBarControlAt(QPoint point) const {
	if (!lightboxStyle()) {
		return false;
	}
	const auto at = [&](bool visible, const QRect &rect) {
		return visible && rect.contains(point);
	};
	return at(true, _closeNav)
		|| at(true, _fullScreenNav)
		|| at(true, _moreNav)
		|| at(_rotateVisible, _rotateNav)
		|| at(_shareVisible, _shareNav)
		|| at(_saveVisible, _saveNav)
		|| at(_drawVisible, _drawNav)
		|| at(_recognizeVisible, _recognizeNav)
		|| at(true, _userpicNav)
		|| at(true, _nameNav)
		|| at(true, _dateNav)
		|| at(true, _headerNav);
}

void OverlayWidget::paintCaptionContent(
		Painter &p,
		QRect outer,
		QRect clip,
		float64 opacity) {
	const auto full = outer.marginsRemoved(st::mediaviewCaptionPadding);
	const auto inner = full.marginsRemoved(
		_stories ? _stories->repostCaptionPadding() : QMargins());
	if (_stories) {
		p.setOpacity(1.);
		if (_stories->repost()) {
			_stories->drawRepostInfo(p, full.x(), full.y(), full.width());
		}
	} else {
		p.setOpacity(opacity);
		p.setBrush(st::mediaviewCaptionBg);
		p.setPen(Qt::NoPen);
		p.drawRoundedRect(
			outer,
			st::mediaviewCaptionRadius,
			st::mediaviewCaptionRadius);
	}
	if (inner.intersects(clip)) {
		p.setPen(st::mediaviewCaptionFg);
		RefreshCaptionQuoteCaches(_captionBlockquoteCache, _captionPreCache);
		_caption.draw(p, {
			.position = inner.topLeft(),
			.availableWidth = inner.width(),
			.palette = &st::mediaviewTextPalette,
			.pre = &_captionPreCache,
			.blockquote = &_captionBlockquoteCache,
			.spoiler = Ui::Text::DefaultSpoilerCache(),
			.pausedEmoji = On(PowerSaving::kEmojiChat),
			.pausedSpoiler = On(PowerSaving::kChatSpoiler),
			.elisionHeight = inner.height(),
			.elisionRemoveFromEnd = _captionSkipBlockWidth,
		});

		if (_captionShowMoreWidth > 0) {
			const auto padding = st::storiesShowMorePadding;
			const auto showMoreLeft = outer.x()
				+ outer.width()
				- padding.right()
				- _captionShowMoreWidth;
			const auto showMoreTop = outer.y()
				+ outer.height()
				- padding.bottom()
				- st::storiesShowMoreFont->height;
			const auto underline = _captionExpandLink
				&& ClickHandler::showAsActive(_captionExpandLink);
			p.setFont(underline
				? st::storiesShowMoreFont->underline()
				: st::storiesShowMoreFont);
			p.drawTextLeft(
				showMoreLeft,
				showMoreTop,
				width(),
				tr::lng_stories_show_more(tr::now));
		}
	}
}

QRect OverlayWidget::captionGeometry() const {
	return _captionRect.marginsAdded(
		st::mediaviewCaptionPadding
	).marginsAdded(
		_stories ? _stories->repostCaptionPadding() : QMargins());
}

void OverlayWidget::paintGroupThumbsContent(
		Painter &p,
		QRect outer,
		QRect clip,
		float64 opacity) {
	p.setOpacity(opacity);
	_groupThumbs->paint(p, outer.x(), outer.y(), width());
	if (_groupThumbs->hidden()) {
		_groupThumbs = nullptr;
		_groupThumbsRect = QRect();
	}
}

bool OverlayWidget::isSaveMsgShown() const {
	return _saveMsgAnimation.animating() || _saveMsgTimer.isActive();
}

float64 OverlayWidget::overLevel(Over control) const {
	auto i = _animationOpacities.find(control);
	return (i == end(_animationOpacities))
		? (_over == control ? 1. : 0.)
		: i->second.current();
}

} // namespace View
} // namespace Media
