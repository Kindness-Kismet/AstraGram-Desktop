/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/power_save_blocker.h"
#include "data/data_document.h"
#include "data/data_poll.h"
#include "media/streaming/media_streaming_instance.h"
#include "media/view/media_view_overlay_widget.h"
#include "media/view/media_view_pip.h"
#include "media/view/media_view_playback_sponsored.h"
#include "media/view/media_view_recognition_translation.h"
#include "ui/effects/ripple_animation.h"
#include "ui/item_text_options.h"
#include "ui/painter.h"
#include "ui/rect.h"
#include "ui/widgets/buttons.h"
#include "styles/style_media_view.h"

namespace Media {
namespace View {

inline constexpr auto kZoomToScreenLevel = 1024;
inline constexpr auto kFrameStepThrottleMs = crl::time(150);
inline constexpr auto kMaxDisplayImageSize = 4096;
inline constexpr auto kShowControlsFrom = 0.4;

[[nodiscard]] inline QSize BoundDisplaySize(
		QSize size,
		int limit = kMaxDisplayImageSize) {
	size = size.expandedTo(QSize(1, 1));
	return (size.width() > limit || size.height() > limit)
		? size.scaled(limit, limit, Qt::KeepAspectRatio).expandedTo(QSize(1, 1))
		: size;
}

[[nodiscard]] inline std::optional<WebPageCollage::Item> PollInputMediaItem(
		const PollMedia &media) {
	if (media.photo) {
		return WebPageCollage::Item(media.photo);
	} else if (media.document && !media.document->sticker()) {
		return WebPageCollage::Item(media.document);
	}
	return std::nullopt;
}

[[nodiscard]] inline std::optional<WebPageCollage::Item> PollAnswerMediaItem(
		const PollAnswer &answer) {
	return PollInputMediaItem(answer.media);
}

class PipDelegate final : public Pip::Delegate {
public:
	PipDelegate(QWidget *parent, not_null<Main::Session*> session);

	void pipSaveGeometry(QByteArray geometry) override;
	QByteArray pipLoadGeometry() override;
	float64 pipPlaybackSpeed() override;
	QWidget *pipParentWidget() override;

private:
	QWidget *_parent = nullptr;
	not_null<Main::Session*> _session;

};

class OverlayWidget::SponsoredButton : public Ui::RippleButton {
public:
	SponsoredButton(QWidget *parent)
	: Ui::RippleButton(parent, st::mediaviewSponsoredButton.ripple) {
	}

	void setText(QString text) {
		_text = Ui::Text::String(
			st::mediaviewSponsoredButton.style,
			std::move(text),
			kDefaultTextOptions,
			width());
		resize(width(), _text.minHeight() * 2);
	}
	void setOpacity(float opacity) {
		_opacity = opacity;
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto &st = st::mediaviewSponsoredButton;

		p.setOpacity(_opacity);

		const auto over = Ui::AbstractButton::isOver();
		const auto down = Ui::AbstractButton::isDown();
		{
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush((over || down) ? st.textBgOver : st.textBg);
			p.drawRoundedRect(
				rect(),
				st::mediaviewCaptionRadius,
				st::mediaviewCaptionRadius);
		}

		Ui::RippleButton::paintRipple(p, 0, 0);

		p.setPen(st.textFg);
		p.setBrush(Qt::NoBrush);
		_text.draw(p, {
			.position = QPoint(
				(width() - _text.maxWidth()) / 2,
				(height() - _text.minHeight()) / 2),
			.outerWidth = width(),
			.availableWidth = width(),
		});
	}

	QImage prepareRippleMask() const override {
		return Ui::RippleAnimation::RoundRectMask(
			size(),
			st::mediaviewCaptionRadius);
	}
	QPoint prepareRippleStartPosition() const override {
		return mapFromGlobal(QCursor::pos())
			- rect::m::pos::tl(st::mediaviewSponsoredButton.padding);
	}

private:
	Ui::Text::String _text;
	float64 _opacity = 1.;

};

struct OverlayWidget::Streamed {
	Streamed(
		not_null<DocumentData*> quality,
		not_null<DocumentData*> original,
		HistoryItem *context,
		Data::FileOrigin origin,
		Fn<void()> waitingCallback);
	Streamed(
		not_null<PhotoData*> photo,
		Data::FileOrigin origin,
		Fn<void()> waitingCallback);

	Streaming::Instance instance;
	std::unique_ptr<PlaybackControls> controls;
	std::unique_ptr<PlaybackSponsored> sponsored;
	std::unique_ptr<base::PowerSaveBlocker> powerSaveBlocker;

	bool ready = false;
	bool withSound = false;
	bool pausedBySeek = false;
	bool resumeOnCallEnd = false;
};

struct OverlayWidget::PipWrap {
	PipWrap(
		QWidget *parent,
		not_null<DocumentData*> document,
		Data::FileOrigin origin,
		not_null<DocumentData*> chosenQuality,
		HistoryItem *context,
		VideoQuality quality,
		std::shared_ptr<Streaming::Document> shared,
		bool screenshotProtected,
		FnMut<void()> closeAndContinue,
		FnMut<void()> destroy);

	PipWrap(const PipWrap &other) = delete;
	PipWrap &operator=(const PipWrap &other) = delete;

	PipDelegate delegate;
	Pip wrapped;
	bool screenshotProtected = false;
	rpl::lifetime lifetime;
};

} // namespace View
} // namespace Media
