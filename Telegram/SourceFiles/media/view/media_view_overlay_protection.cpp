/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_widget.h"

#include "core/application.h"
#include "core/core_screenshot_protection.h"
#include "data/data_story.h"
#include "extras/features/media_viewer/viewer_host.h"
#include "history/history.h"
#include "history/history_item.h"
#include "media/stories/media_stories_view.h"
#include "media/view/media_view_group_thumbs.h"
#include "platform/platform_specific.h"
#include "ui/widgets/rp_window.h"

#include <QtCore/QVariant>
#include <QtGui/QWindow>

namespace Media::View {

bool OverlayWidget::contentNeedsScreenshotProtection() const {
	if (const auto story = _stories ? _stories->story() : nullptr) {
		return story->forbidsForward();
	}
	return (_history && !_history->peer->allowsForwarding())
		|| (_message && _message->forbidsSaving());
}

void OverlayWidget::applyScreenshotProtection() {
	if (_embeddedHost) {
		_embeddedHost->setContentScreenshotProtected(_screenshotProtected);
		return;
	}
	_window->setProperty(
		"ExtrasContentScreenshotProtected",
		_screenshotProtected || _retireProtectedWindow);
	Platform::SetWindowScreenshotProtection(
		_window,
		_screenshotProtected
			|| _retireProtectedWindow
			|| Core::App().screenshotProtection().active(_window));
}

void OverlayWidget::refreshScreenshotProtection(bool carry) {
	const auto was = _screenshotProtected;
	_screenshotProtected = carry || contentNeedsScreenshotProtection();
	if (_screenshotProtected) {
		_retireProtectedWindow = false;
	} else if (was
		&& !_embeddedHost
		&& Platform::ScreenshotProtectionSupported()) {
		if (isHidden()) {
			destroyProtectedWindow();
		} else {
			_retireProtectedWindow = true;
			_groupThumbs = nullptr;
			_groupThumbsRect = QRect();
			_chapterAnimation.stop();
			_chapterTimer.cancel();
			InvokeQueued(_window, [=] { replaceProtectedWindow(); });
		}
	}
	applyScreenshotProtection();
	if (_screenshotProtected
		&& _smtcSink
		&& _smtcDocument
		&& base::take(_smtcThumbnailSet)) {
		_smtcSink->videoSetThumbnail(QImage());
	}
}

void OverlayWidget::destroyProtectedWindow() {
	// Leaving the top level makes Qt drop the protected frame's texture.
	_widget->setParent(nullptr);
	_widget->setParent(_body);
	_widget->lower();
	_titleBugWorkaround->lower();
	window()->destroy();
}

void OverlayWidget::replaceProtectedWindow() {
	if (!_retireProtectedWindow || _embeddedHost) {
		return;
	}
	destroyProtectedWindow();
	_retireProtectedWindow = false;
	_widget->show();
	displayFinished(anim::activation::normal);
}

} // namespace Media::View
