/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/view/media_view_overlay_raster.h"

#include "media/stories/media_stories_view.h"
#include "media/view/media_view_pip.h"
#include "media/view/media_view_video_stream.h"
#include "platform/platform_overlay_widget.h"
#include "ui/painter.h"

#include "styles/style_media_view.h"
#include "styles/style_extras_styles.h"

namespace Media::View {
namespace {

[[nodiscard]] QRectF StoryCropRect(QSizeF imageSize, QSizeF targetSize) {
	if (imageSize.isEmpty() || targetSize.isEmpty()) {
		return QRectF();
	}
	const auto targetAspect = targetSize.width() / targetSize.height();
	const auto imageAspect = imageSize.width() / imageSize.height();
	if (imageAspect > targetAspect) {
		const auto cropW = imageSize.height() * targetAspect;
		return QRectF(
			(imageSize.width() - cropW) / 2.,
			0.,
			cropW,
			imageSize.height());
	} else if (imageAspect < targetAspect) {
		const auto cropH = imageSize.width() / targetAspect;
		return QRectF(
			0.,
			(imageSize.height() - cropH) / 2.,
			imageSize.width(),
			cropH);
	}
	return QRectF();
}

} // namespace

OverlayWidget::RendererSW::RendererSW(not_null<OverlayWidget*> owner)
: _owner(owner)
, _transparentBrush(style::TransparentPlaceholder()) {
}

bool OverlayWidget::RendererSW::handleHideWorkaround() {
	// This is needed on Windows or Linux,
	// because on reopen it blinks with the last shown content.
	return _owner->_hideWorkaround != nullptr;
}

void OverlayWidget::RendererSW::paintFallback(
		Painter &p,
		const QRegion &clip,
		Ui::GL::Backend backend) {
	if (handleHideWorkaround()) {
		p.setCompositionMode(QPainter::CompositionMode_Source);
		p.fillRect(clip.boundingRect(), Qt::transparent);
		return;
	}
	if (const auto stream = _owner->_videoStream.get()) {
		stream->ensureBorrowedRenderer();
	}
	_p = &p;
	_clip = &clip;
	_clipOuter = clip.boundingRect();
	_owner->paint(this);
	_p = nullptr;
	_clip = nullptr;
}

void OverlayWidget::RendererSW::paintBackground() {
	const auto shown = _owner->shownProgress();
	const auto region = (shown >= 1. && _owner->opaqueContentShown())
		? (*_clip - _owner->finalContentRect())
		: *_clip;

	const auto m = _p->compositionMode();
	_p->setCompositionMode(QPainter::CompositionMode_Source);
	_p->setOpacity(1.);
	for (const auto &rect : region) {
		_p->fillRect(rect, Qt::transparent);
	}
	const auto bg = _owner->backdropColor();
	const auto backdrop = _owner->backdropOpacity();
	_p->setCompositionMode(QPainter::CompositionMode_Plus);
	_p->setOpacity(shown * (1. - backdrop));
	if (backdrop < 1.) {
		for (const auto &rect : region) {
			_p->fillRect(rect, bg);
		}
	}
	if (backdrop > 0.) {
		_p->setClipRegion(region);
		_p->setOpacity(shown * backdrop);
		_p->drawImage(_owner->backdropRect(), _owner->_backdrop);
		_p->setClipping(false);
	}
	_p->setOpacity(1.);
	_p->setCompositionMode(QPainter::CompositionMode_Source);
	if (const auto notch = _owner->topNotchSkip()) {
		const auto top = QRect(0, 0, _owner->width(), notch);
		if (const auto black = top.intersected(_clipOuter); !black.isEmpty()) {
			_p->fillRect(black, Qt::black);
		}
	}
	_p->setCompositionMode(m);
}

void OverlayWidget::RendererSW::paintVideoStream() {
	_owner->_videoStream->borrowedPaint(*_p, *_clip);
}

QRect OverlayWidget::RendererSW::TransformRect(
		QRectF geometry,
		int rotation) {
	const auto center = geometry.center();
	const auto rect = ((rotation % 180) == 90)
		? QRectF(
			center.x() - geometry.height() / 2.,
			center.y() - geometry.width() / 2.,
			geometry.height(),
			geometry.width())
		: geometry;
	return QRect(
		int(rect.x()),
		int(rect.y()),
		int(rect.width()),
		int(rect.height()));
}

void OverlayWidget::RendererSW::paintTransformedVideoFrame(
		ContentGeometry geometry) {
	Expects(_owner->_streamed != nullptr);

	const auto rotation = int(geometry.rotation);
	const auto rect = TransformRect(geometry.rect, rotation);
	if (!rect.intersects(_clipOuter)) {
		return;
	}
	const auto image = _owner->videoFrame();
	const auto sourceRect = _owner->_stories
		? StoryCropRect(QSizeF(image.size()), geometry.rect.size())
		: QRectF();
	_p->save();
	_p->setOpacity(geometry.opacity);
	paintTransformedImage(image, rect, rotation, sourceRect);
	paintControlsFade(rect, geometry);
	_p->restore();
}

void OverlayWidget::RendererSW::paintTransformedStaticContent(
		const QImage &image,
		ContentGeometry geometry,
		bool semiTransparent,
		bool fillTransparentBackground,
		int index) {
	const auto rotation = int(geometry.rotation);
	const auto rect = TransformRect(geometry.rect, rotation);
	if (!rect.intersects(_clipOuter)) {
		return;
	}

	_p->save();
	_p->setOpacity(geometry.opacity);
	if (fillTransparentBackground) {
		_p->fillRect(rect, _transparentBrush);
	}
	if (!image.isNull()) {
		const auto sourceRect = _owner->_stories
			? StoryCropRect(QSizeF(image.size()), geometry.rect.size())
			: QRectF();
		paintTransformedImage(
			scaledStaticContent(image, geometry.rect.size()),
			rect,
			rotation,
			sourceRect);
	}
	paintControlsFade(rect, geometry);
	_p->restore();
}

const QImage &OverlayWidget::RendererSW::scaledStaticContent(
		const QImage &image,
		QSizeF size) {
	const auto ratio = _owner->widget()->devicePixelRatioF();
	const auto target = (size * ratio).toSize();
	if (_owner->_stories
		|| target.isEmpty()
		|| target.width() >= image.width()
		|| target.height() >= image.height()) {
		return image;
	}
	if (_staticContentScaledKey != image.cacheKey()
		|| _staticContentScaled.size() != target) {
		// QPainter samples 2x2 pixels and aliases when downscaling over 2x
		_staticContentScaled = image.scaled(
			target,
			Qt::IgnoreAspectRatio,
			Qt::SmoothTransformation);
		_staticContentScaledKey = image.cacheKey();
	}
	return _staticContentScaled;
}

void OverlayWidget::RendererSW::paintControlsFade(
		QRect content,
		const ContentGeometry &geometry) {
	auto opacity = geometry.controlsOpacity;
	if (geometry.fade > 0.) {
		_p->setOpacity(geometry.fade);
		_p->fillRect(content, Qt::black);
		opacity *= 1. - geometry.fade;
	}

	_p->setOpacity(opacity);
	_p->setClipRect(content);
	const auto width = _owner->width();
	const auto stories = (_owner->_stories != nullptr);
	if (!stories || geometry.topShadowShown) {
		const auto flip = !stories && !_owner->topShadowOnTheRight();
		const auto &top = stories
			? st::storiesShadowTop
			: st::mediaviewShadowTop;
		const auto topShadow = stories
			? QRect(
				content.topLeft(),
				QSize(content.width(), top.height()))
			: QRect(
				QPoint(flip ? 0 : (width - top.width()), 0),
				top.size());
		if (topShadow.intersected(content).intersects(_clipOuter)) {
			if (stories) {
				top.fill(*_p, topShadow);
			} else if (flip) {
				if (_topShadowCache.isNull()
					|| _topShadowColor != st::imageBg->c) {
					_topShadowColor = st::imageBg->c;
					_topShadowCache = top.instance(
						_topShadowColor).mirrored(true, false);
				}
				_p->drawImage(0, 0, _topShadowCache);
			} else {
				top.paint(*_p, topShadow.topLeft(), width);
			}
		}
	}
	const auto &bottom = stories
		? st::storiesShadowBottom
		: st::mediaviewShadowBottom;
	const auto bottomStart = _owner->height() - geometry.bottomShadowSkip;
	const auto bottomShadow = QRect(
		QPoint(0, bottomStart - bottom.height()),
		QSize(width, bottom.height()));
	if (bottomShadow.intersected(content).intersects(_clipOuter)) {
		bottom.fill(*_p, bottomShadow);
	}
	_p->setClipping(false);
	_p->setOpacity(1.);
	if (bottomStart < content.y() + content.height()) {
		_p->fillRect(
			content.x(),
			bottomStart,
			content.width(),
			content.y() + content.height() - bottomStart,
			QColor(0, 0, 0, 88));
	}
}

void OverlayWidget::RendererSW::paintTransformedImage(
		const QImage &image,
		QRect rect,
		int rotation,
		const QRectF &sourceRect) {
	auto hq = PainterHighQualityEnabler(*_p);
	if (UsePainterRotation(rotation)) {
		if (rotation) {
			_p->save();
			_p->rotate(rotation);
		}
		if (sourceRect.isValid()) {
			_p->drawImage(QRectF(RotatedRect(rect, rotation)), image, sourceRect);
		} else {
			_p->drawImage(RotatedRect(rect, rotation), image);
		}
		if (rotation) {
			_p->restore();
		}
	} else {
		_p->drawImage(rect, _owner->transformShownContent(image, rotation));
	}
}

void OverlayWidget::RendererSW::paintRadialLoading(
		QRect inner,
		bool radial,
		float64 radialOpacity) {
	_owner->paintRadialLoadingContent(*_p, inner, radial, radialOpacity);
}

void OverlayWidget::RendererSW::paintThemePreview(QRect outer) {
	_owner->paintThemePreviewContent(*_p, outer, _clipOuter);
}

void OverlayWidget::RendererSW::paintDocumentBubble(
		QRect outer,
		QRect icon) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintDocumentBubbleContent(*_p, outer, icon, _clipOuter);
		if (icon.intersects(_clipOuter)) {
			_owner->paintRadialLoading(this);
		}
	}
}

void OverlayWidget::RendererSW::paintSaveMsg(QRect outer) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintSaveMsgContent(*_p, outer, _clipOuter);
	}
}

void OverlayWidget::RendererSW::paintChapter(QRect outer) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintChapterContent(*_p, outer, _clipOuter);
	}
}

void OverlayWidget::RendererSW::paintSpeedBoost(QRect outer) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintSpeedBoostContent(*_p, outer, _clipOuter);
	}
}

void OverlayWidget::RendererSW::paintControlsStart() {
}

void OverlayWidget::RendererSW::paintControl(
		Over control,
		QRect over,
		float64 overOpacity,
		QRect inner,
		float64 innerOpacity,
		const style::icon &icon) {
	if (!over.isEmpty() && !over.intersects(_clipOuter)) {
		return;
	}
	if (!over.isEmpty() && overOpacity > 0 && _owner->lightboxStyle()) {
		auto hq = PainterHighQualityEnabler(*_p);
		_p->setOpacity(overOpacity * kOverBackgroundOpacity);
		_p->setPen(Qt::NoPen);
		_p->setBrush(OverBackgroundColor());
		if (control == Over::Left || control == Over::Right) {
			_p->drawEllipse(over);
		} else {
			const auto radius = st::extrasViewerTopBarButtonRadius;
			_p->drawRoundedRect(over, radius, radius);
		}
	} else if (!over.isEmpty() && overOpacity > 0) {
		if (_overControlImage.isNull()) {
			validateOverControlImage();
		}
		_p->setOpacity(overOpacity);
		_p->drawImage(over.topLeft(), _overControlImage);
	}
	if (inner.intersects(_clipOuter)) {
		_p->setOpacity(innerOpacity);
		icon.paintInCenter(*_p, inner);
	}
}

void OverlayWidget::RendererSW::paintFooter(QRect outer, float64 opacity) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintFooterContent(*_p, outer, _clipOuter, opacity);
	}
}

void OverlayWidget::RendererSW::paintTopBarSeparator(
		QRect rect,
		float64 opacity) {
	if (rect.intersects(_clipOuter)) {
		_p->setOpacity(opacity);
		_p->fillRect(rect, st::mediaviewControlFg);
	}
}

void OverlayWidget::RendererSW::paintCaption(QRect outer, float64 opacity) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintCaptionContent(*_p, outer, _clipOuter, opacity);
	}
}

void OverlayWidget::RendererSW::paintGroupThumbs(
		QRect outer,
		float64 opacity) {
	if (outer.intersects(_clipOuter)) {
		_owner->paintGroupThumbsContent(*_p, outer, _clipOuter, opacity);
	}
}

void OverlayWidget::RendererSW::paintRoundedCorners(float64 radius) {
	if (!_owner->lightboxStyle()) {
		// The RpWindow rounding overlay will do the job.
		return;
	}
	// 窗口内查看器的窗口没有系统圆角，按宿主圆角把四角擦成透明；
	// 弧线向外多盖半个物理像素，压住系统边框内沿漏出的宿主内容，直边不变。
	const auto rect = QRectF(_owner->_widget->rect());
	auto corners = QPainterPath();
	corners.addRect(rect);
	const auto rounding = _owner->roundingRect();
	const auto overlap = 0.5 / _owner->_widget->devicePixelRatioF();
	auto bounds = QPainterPath();
	bounds.addRect(rounding);
	auto rounded = QPainterPath();
	rounded.addRoundedRect(
		rounding.marginsAdded({ overlap, overlap, overlap, overlap }),
		radius + overlap,
		radius + overlap);
	rounded = rounded.intersected(bounds);
	auto hq = PainterHighQualityEnabler(*_p);
	const auto mode = _p->compositionMode();
	_p->setCompositionMode(QPainter::CompositionMode_DestinationOut);
	_p->fillPath(corners.subtracted(rounded), Qt::black);
	_p->setCompositionMode(mode);
}

void OverlayWidget::RendererSW::paintStoriesSiblingPart(
		int index,
		const QImage &image,
		QRect rect,
		float64 opacity) {
	const auto changeOpacity = (opacity != 1.);
	if (changeOpacity) {
		_p->setOpacity(opacity);
	}
	_p->drawImage(rect, image);
	if (changeOpacity) {
		_p->setOpacity(1.);
	}
}

void OverlayWidget::RendererSW::validateOverControlImage() {
	const auto size = QSize(st::mediaviewIconOver, st::mediaviewIconOver);
	const auto alpha = base::SafeRound(kOverBackgroundOpacity * 255);
	_overControlImage = QImage(
		size * style::DevicePixelRatio(),
		QImage::Format_ARGB32_Premultiplied);
	_overControlImage.setDevicePixelRatio(style::DevicePixelRatio());
	_overControlImage.fill(Qt::transparent);

	Painter p(&_overControlImage);
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	auto color = OverBackgroundColor();
	color.setAlpha(alpha);
	p.setBrush(color);
	p.drawEllipse(QRect(QPoint(), size));
}

} // namespace Media::View
