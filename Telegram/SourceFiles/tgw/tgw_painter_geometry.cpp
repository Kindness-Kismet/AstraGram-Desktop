/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "tgw/tgw_painter.h"

#include <QtGui/QTransform>

#include <cmath>

namespace Tgw {

bool KeepsAxes(const QTransform &transform) {
	return (transform.m12() == 0.)
		&& (transform.m21() == 0.)
		&& (transform.m13() == 0.)
		&& (transform.m23() == 0.)
		&& (transform.m33() == 1.)
		&& (transform.type() < QTransform::TxProject);
}

bool FiniteRect(const twlite::Rect &rect) {
	return std::isfinite(rect.x)
		&& std::isfinite(rect.y)
		&& std::isfinite(rect.w)
		&& std::isfinite(rect.h);
}

bool Structural(twlite::Cmd kind) {
	using Cmd = twlite::Cmd;
	constexpr auto kinds = std::array{
		Cmd::ClipPush,
		Cmd::ClipPop,
		Cmd::GroupPush,
		Cmd::GroupPop,
		Cmd::FilterPush,
		Cmd::FilterPop,
	};
	return ranges::contains(kinds, kind);
}

std::pair<int, int> TrimWindow(int top, int bottom) {
	return { top - int(kTrimReach), bottom + int(kTrimReach) };
}

bool Finite(QPointF point) {
	return std::isfinite(point.x()) && std::isfinite(point.y());
}

bool Finite(const QTransform &transform) {
	const auto values = std::array{
		transform.m11(),
		transform.m12(),
		transform.m21(),
		transform.m22(),
		transform.dx(),
		transform.dy(),
	};
	return ranges::all_of(values, [](qreal value) {
		return std::isfinite(value);
	});
}

std::vector<float64> DashPattern(const std::vector<float> &dashes) {
	const auto finite = [](float value) {
		return std::isfinite(value);
	};
	if (dashes.empty() || !ranges::all_of(dashes, finite)) {
		return {};
	}
	const auto count = dashes.size();
	const auto size = (count % 2) ? (count * 2) : count;
	auto result = std::vector<float64>();
	result.reserve(size);
	for (auto i = size_t(); i != size; ++i) {
		result.push_back(std::max(float64(dashes[i % count]), 0.));
	}
	const auto positive = [](float64 value) {
		return (value > 0.);
	};
	return ranges::any_of(result, positive)
		? result
		: std::vector<float64>();
}

float64 StrokeReach(float64 width, float64 miterLimit) {
	return width * std::max(miterLimit, 2.) / 2.;
}

} // namespace Tgw
