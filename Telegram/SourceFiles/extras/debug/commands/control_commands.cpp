#ifdef _DEBUG
#include "extras/ui/controls/click_feedback.h"
#include "extras/debug/commands/commands_internal.h"
#include "extras/debug/debug_login.h"
#include "extras/ui/components/floating_surface.h"

#include "core/application.h"
#include "chat_helpers/stickers_list_footer.h"
#include "ui/abstract_button.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"

#include <QAbstractButton>
#include <QApplication>
#include <QEnterEvent>
#include <QLabel>
#include <QKeyEvent>
#include <QShortcut>
#include <QShortcutEvent>
#include <QMap>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPointingDevice>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QFileInfo>
#include <QUrl>
#include <QPointer>
#include <QWidget>
#include <QAccessible>
#include <QContextMenuEvent>
#include <cmath>
#include <QLineEdit>
#include <QTextEdit>
#include <QComboBox>
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "settings/settings_card_layout.h"
#include "settings/settings_common.h"

namespace ExtrasDebug::Commands {
namespace {

using json = nlohmann::json;

QPointer<QWidget> selectedWindow;
QPointer<QWidget> pressedMouseReceiver;

// ---- UI 探查与合成交互 ----

// list 的 #index 与 click 的序号寻址共用这份先序 DFS 顺序，改遍历顺序等于
// 让所有序号失效，勿动。
struct WidgetInfo {
	QPointer<QWidget> widget;
	QWidget *root = nullptr; // 所属顶层窗口，visible/enabled 判定基准
	int depth = 0;
};

[[nodiscard]] std::vector<WidgetInfo> CollectWidgets(bool allTopLevels) {
	auto result = std::vector<WidgetInfo>();
	auto stack = std::vector<std::pair<QWidget*, int>>();
	const auto pushRoot = [&](QWidget *root) {
		stack.emplace_back(root, 0);
	};
	if (allTopLevels) {
		const auto tops = QApplication::topLevelWidgets();
		for (auto i = tops.rbegin(); i != tops.rend(); ++i) {
			pushRoot(*i);
		}
	} else {
		const auto window = controlWindow();
		if (window) {
			pushRoot(window);
		}
	}
	while (!stack.empty()) {
		const auto [widget, depth] = stack.back();
		stack.pop_back();
		if (!widget) {
			continue;
		}
		result.push_back({ widget, widget->window(), depth });
		const auto children = widget->findChildren<QWidget*>(
			QString(),
			Qt::FindDirectChildrenOnly);
		// 逆序入栈，出栈即恢复先序。
		for (auto i = children.rbegin(); i != children.rend(); ++i) {
			stack.emplace_back(*i, depth + 1);
		}
	}
	return result;
}

[[nodiscard]] QString WidgetText(const QWidget *widget) {
	if (const auto button = qobject_cast<const QAbstractButton*>(widget)) {
		return button->text();
	}
	if (const auto label = qobject_cast<const QLabel*>(widget)) {
		return label->text();
	}
	if (const auto rp = dynamic_cast<const Ui::RpWidget*>(widget)) {
		return const_cast<Ui::RpWidget*>(rp)->accessibilityName();
	}
	return QString();
}

[[nodiscard]] json DescribeWidget(const WidgetInfo &info) {
	const auto widget = info.widget.data();
	const auto topLeft = widget->mapToGlobal(QPoint(0, 0));
	return json{
		{ "index", nullptr }, // 由 ControlList 填全树序号
		{ "depth", info.depth },
		{ "class", widget->metaObject()->className() },
		{ "name", widget->objectName().toStdString() },
		{ "accessible", widget->accessibleName().toStdString() },
		{ "text", WidgetText(widget).toStdString() },
		{ "rect", json{ widget->x(), widget->y(), widget->width(), widget->height() } },
		{ "globalRect", json{ topLeft.x(), topLeft.y(), widget->width(), widget->height() } },
		{ "visible", widget->isVisibleTo(info.root) },
		{ "enabled", widget->isEnabledTo(info.root) },
		{ "isWindow", widget->isWindow() },
	};
}

// 过滤只作用于展示，序号始终是全树序号，保证 click #index 与 list 对得上。
[[nodiscard]] bool MatchesFilter(const WidgetInfo &info, const QString &filter) {
	if (filter.isEmpty()) {
		return true;
	}
	const auto widget = info.widget.data();
	if (filter == u"@scroll"_q) {
		return dynamic_cast<Ui::ScrollArea*>(widget)
			|| dynamic_cast<Ui::ElasticScroll*>(widget);
	}
	if (filter == u"@menu"_q) {
		return dynamic_cast<Ui::PopupMenu*>(widget);
	}
	return widget->objectName().contains(filter, Qt::CaseInsensitive)
		|| QString::fromLatin1(widget->metaObject()->className())
			.contains(filter, Qt::CaseInsensitive)
		|| widget->accessibleName().contains(filter, Qt::CaseInsensitive)
		|| WidgetText(widget).contains(filter, Qt::CaseInsensitive);
}

[[nodiscard]] Result ControlList(const QStringList &args) {
	auto filter = QString();
	auto all = false;
	for (const auto &arg : args) {
		if (arg == u"--all"_q) {
			all = true;
		} else if (filter.isEmpty()) {
			filter = arg;
		} else {
			return Result::Err(u"usage: control.list [filter] [--all]"_q);
		}
	}
	const auto widgets = CollectWidgets(all);
	if (widgets.empty()) {
		return Result::Err(u"no active window"_q);
	}
	constexpr auto kMaxShown = 500;
	auto nodes = json::array();
	auto shown = 0;
	auto truncated = false;
	for (auto i = 0; i < int(widgets.size()); ++i) {
		if (!MatchesFilter(widgets[i], filter)) {
			continue;
		}
		if (shown >= kMaxShown) {
			truncated = true;
			break;
		}
		auto node = DescribeWidget(widgets[i]);
		node["index"] = i;
		nodes.push_back(std::move(node));
		++shown;
	}
	return Result::Ok(Compact(json{
		{ "total", widgets.size() },
		{ "shown", shown },
		{ "truncated", truncated },
		{ "widgets", std::move(nodes) },
	}));
}

[[nodiscard]] QWidget *findControl(const QString &selector, bool all = false) {
	if (selector == u"@menu"_q) {
		return Ui::PopupMenu::Active();
	}
	const auto widgets = CollectWidgets(all);
	if (selector.startsWith(u'#')) {
		auto ok = false;
		const auto index = selector.mid(1).toInt(&ok);
		return (ok && index >= 0 && index < int(widgets.size()))
			? widgets[index].widget.data()
			: nullptr;
	}
	// 多套聊天输入区会同时存在，只定位当前可见的控件。
	const auto named = [&](const auto &candidates, bool accessible) -> QWidget* {
		for (const auto &info : candidates) {
			const auto widget = info.widget.data();
			if (widget && widget->isVisible()
				&& (accessible ? widget->accessibleName() : widget->objectName()) == selector) {
				return widget;
			}
		}
		return nullptr;
	};
	if (const auto widget = named(widgets, false)) {
		return widget;
	}
	const auto topLevels = all ? widgets : CollectWidgets(true);
	if (const auto widget = named(topLevels, false)) {
		return widget;
	}
	if (const auto widget = named(topLevels, true)) return widget;
	for (const auto &info : topLevels) {
		if (info.widget && info.widget->isVisible() && WidgetText(info.widget) == selector) {
			return info.widget;
		}
	}
	return nullptr;
}

[[nodiscard]] Result describeControlWindow() {
	const auto window = controlWindow();
	if (!window) {
		return Result::Err(u"no visible control window"_q);
	}
	return Result::Ok(Compact(json{
		{ "target", selectedWindow ? window->objectName().toStdString() : "main" },
		{ "width", window->width() },
		{ "height", window->height() },
	}));
}

[[nodiscard]] Result selectControlWindow(const QStringList &args) {
	if (args.empty()) {
		return describeControlWindow();
	}
	if (args.size() != 1) {
		return Result::Err(u"usage: control.window [main|objectName|#index]"_q);
	}
	if (args.front() == u"main"_q) {
		selectedWindow.clear();
		return describeControlWindow();
	}
	// 没有 objectName 的窗口（如媒体查看器）按 control.list --all 的序号选择。
	if (args.front().startsWith(u'#')) {
		const auto window = findControl(args.front(), true);
		if (!window || !window->isWindow() || !window->isVisible()) {
			return Result::Err(u"visible top-level window not found"_q);
		}
		selectedWindow = window;
		return describeControlWindow();
	}
	const auto windows = QApplication::topLevelWidgets();
	const auto i = ranges::find_if(windows, [&](QWidget *window) {
		return window->isVisible() && window->objectName() == args.front();
	});
	if (i == windows.end()) {
		return Result::Err(u"visible top-level window not found"_q);
	}
	selectedWindow = *i;
	return describeControlWindow();
}

// 事件回调可能销毁控件；控件已销毁时跳过发送并返回 false。
bool sendIfAlive(const QPointer<QWidget> &widget, QEvent &&event) {
	return widget && QApplication::sendEvent(widget, &event);
}

// 与鼠标松开的顺序一致：复选框先切换、单选框只选中，再通知点击回调。
void activateButton(not_null<Ui::AbstractButton*> button) {
	const auto alive = QPointer<QWidget>(button.get());
	// Radiobutton 隐藏了同名接口，经基类访问；值不变时 setChecked 不通知。
	if (const auto checkbox = dynamic_cast<Ui::Checkbox*>(button.get())) {
		const auto radio = dynamic_cast<Ui::Radiobutton*>(button.get());
		checkbox->setChecked(radio || !checkbox->checked());
	}
	if (alive) {
		button->clicked({}, Qt::LeftButton);
	}
}

[[nodiscard]] Result ControlClick(const QStringList &args) {
	auto selector = QString();
	auto all = false;
	auto mouse = false;
	for (const auto &arg : args) {
		if (arg == u"--all"_q) {
			all = true;
		} else if (arg == u"--mouse"_q) {
			mouse = true;
		} else if (selector.isEmpty()) {
			selector = arg;
		} else {
			return Result::Err(
				u"usage: control.click <objectName | #index> [--all] [--mouse]"_q);
		}
	}
	if (selector.isEmpty()) {
		return Result::Err(
			u"usage: control.click <objectName | #index> [--all] [--mouse]"_q);
	}
	const auto target = findControl(selector, all);
	if (!target) {
		return Result::Err(u"widget not found: "_q
			+ selector
			+ u", run control.list to list"_q);
	}
	if (!target->isVisible()) {
		return Result::Err(u"widget is not visible: "_q + selector);
	}
	if (!target->isEnabled()) {
		return Result::Err(u"widget is disabled: "_q + selector);
	}
	// 语义触发优先：AbstractButton 直接执行控件动作，不受命中偏移和遮挡影响。
	// lib_ui 不挂 Q_OBJECT，qobject_cast 不可用，dynamic_cast 走 RTTI。
	if (const auto button = dynamic_cast<Ui::AbstractButton*>(target)
		; button && !mouse) {
		// 回调可能销毁按钮自身（菜单项点击后 PopupMenu 整体销毁），
		// 返回字段必须先拷值，触发后不再访问 target。
		const auto className = QString::fromLatin1(
			target->metaObject()->className()).toStdString();
		const auto objectName = target->objectName().toStdString();
		activateButton(button);
		return Result::Ok(Compact(json{
			{ "class", className },
			{ "name", objectName },
			{ "mode", "semantic" },
		}));
	}
	// 命中测试找最深子控件，模拟真实分发：事件先给子控件，不消费再冒泡。
	const auto center = target->rect().center();
	const auto root = mouse ? target->window() : target;
	const auto hit = root->childAt(root->mapFromGlobal(
		target->mapToGlobal(center)));
	if (mouse && (!hit || (hit != target && !target->isAncestorOf(hit)))) {
		return Result::Err(u"widget is covered at its center"_q);
	}
	const auto receiver = hit ? static_cast<QWidget*>(hit) : target;
	const auto local = QPointF(receiver->mapFromGlobal(target->mapToGlobal(center)));
	const auto windowPos = QPointF(
		receiver->window()->mapFromGlobal(receiver->mapToGlobal(local.toPoint())));
	const auto global = QPointF(receiver->mapToGlobal(local.toPoint()));
	// 事件处理（release 触发点击回调）可能销毁 receiver/target（如菜单项
	// 点击后 PopupMenu 整体销毁），返回字段先拷值，每步发送前用 QPointer 验活。
	const auto targetClass = QString::fromLatin1(
		target->metaObject()->className()).toStdString();
	const auto targetName = target->objectName().toStdString();
	const auto receiverClass = QString::fromLatin1(
		receiver->metaObject()->className()).toStdString();
	const auto receiverName = receiver->objectName().toStdString();
	const auto alive = QPointer<QWidget>(receiver);

	sendIfAlive(alive, QEnterEvent(local, windowPos, global));
	const auto handled = sendIfAlive(alive, QMouseEvent(
		QEvent::MouseButtonPress,
		local,
		windowPos,
		global,
		Qt::LeftButton,
		Qt::LeftButton,
		Qt::NoModifier));
	sendIfAlive(alive, QMouseEvent(
		QEvent::MouseButtonRelease,
		local,
		windowPos,
		global,
		Qt::LeftButton,
		Qt::NoButton,
		Qt::NoModifier));
	sendIfAlive(alive, QEvent(QEvent::Leave));
	return Result::Ok(Compact(json{
		{ "class", targetClass },
		{ "name", targetName },
		{ "receiver", receiverClass },
		{ "receiverName", receiverName },
		{ "point", json{ global.x(), global.y() } },
		{ "handled", handled },
		{ "destroyed", !alive },
	}));
}

// 直接修改输入控件，供多行布局验证使用，不触发发送动作。
[[nodiscard]] Result controlInput(const QStringList &args) {
	if (args.size() != 2 || !args[1].startsWith(u"b64:"_q)) {
		return Result::Err(u"usage: control.input <objectName> <base64>"_q);
	}
	const auto target = findControl(args.front());
	if (!target || !target->isVisible() || !target->isEnabled()) {
		return Result::Err(u"editable input not found"_q);
	}
	const auto text = QString::fromUtf8(
		QByteArray::fromBase64(args[1].mid(4).toLatin1()));
	auto previous = QString();
	if (const auto field = dynamic_cast<Ui::InputField*>(target)) {
		previous = field->getLastText();
		field->setTextWithTags({ text, {} });
	} else if (const auto editor = qobject_cast<QTextEdit*>(target);
			editor && !editor->isReadOnly()) {
		previous = editor->toPlainText();
		editor->selectAll();
		editor->insertPlainText(text);
	} else {
		return Result::Err(u"editable input not found"_q);
	}
	return Result::Ok(Compact(json{
		{ "previousText", previous.toStdString() },
		{ "length", text.size() },
		{ "height", target->height() },
	}));
}

[[nodiscard]] Result controlKey(const QStringList &args) {
	if (args.size() != 2) {
		return Result::Err(u"usage: control.key <objectName | #index | @menu> <key>"_q);
	}
	static const auto keys = QMap<QString, Qt::Key>{
		{ u"escape"_q, Qt::Key_Escape },
		{ u"backspace"_q, Qt::Key_Backspace },
		{ u"up"_q, Qt::Key_Up },
		{ u"down"_q, Qt::Key_Down },
		{ u"left"_q, Qt::Key_Left },
		{ u"right"_q, Qt::Key_Right },
		{ u"enter"_q, Qt::Key_Return },
		{ u"tab"_q, Qt::Key_Tab },
		{ u"space"_q, Qt::Key_Space },
	};
	const auto key = keys.constFind(args[1]);
	// 一串数字逐位按下，供验证码这类逐位输入的控件使用。
	const auto digits = !args[1].isEmpty()
		&& (args[1].size() <= 16)
		&& ranges::all_of(args[1], [](QChar ch) {
			return (ch >= u'0') && (ch <= u'9');
		});
	const auto sequence = (key != keys.cend())
		? QKeySequence(*key)
		: QKeySequence::fromString(args[1], QKeySequence::PortableText);
	const auto single = sequence.count() == 1
		&& sequence[0].key() != Qt::Key_unknown
		&& sequence[0].key() != Qt::Key(0);
	auto target = QPointer<QWidget>(findControl(args[0]));
	if ((!single && !digits)
		|| !target
		|| !target->isVisible()
		|| !target->isEnabled()) {
		return Result::Err(u"expected a visible enabled control and a supported key"_q);
	}
	if (const auto field = dynamic_cast<Ui::InputField*>(target.data())) {
		target = field->rawTextEdit().get();
	}
	if (digits) {
		for (const auto ch : args[1]) {
			const auto digit = Qt::Key(Qt::Key_0 + ch.digitValue());
			sendIfAlive(target, QKeyEvent(QEvent::KeyPress, digit, Qt::NoModifier, ch));
			sendIfAlive(target, QKeyEvent(QEvent::KeyRelease, digit, Qt::NoModifier, ch));
		}
		return Result::Ok(u"sent"_q);
	}
	const auto combination = sequence[0];
	const auto modifiers = combination.keyboardModifiers();
	const auto text = (combination.key() == Qt::Key_Space
		&& modifiers == Qt::NoModifier) ? u" "_q : QString();
	sendIfAlive(target, QKeyEvent(
		QEvent::KeyPress, combination.key(), modifiers, text));
	sendIfAlive(target, QKeyEvent(
		QEvent::KeyRelease, combination.key(), modifiers, text));
	return Result::Ok(u"sent"_q);
}

[[nodiscard]] Result controlShortcut(const QStringList &args) {
	if (args.size() != 2) {
		return Result::Err(u"usage: control.shortcut <target> <sequence>"_q);
	}
	const auto target = findControl(args.front());
	const auto sequence = QKeySequence::fromString(args[1], QKeySequence::PortableText);
	if (!target || !target->isVisible() || !target->isEnabled() || sequence.isEmpty()) {
		return Result::Err(u"expected a visible enabled control and a shortcut sequence"_q);
	}
	auto match = QPointer<QShortcut>();
	for (const auto shortcut : target->findChildren<QShortcut*>()) {
		if (!shortcut->isEnabled() || shortcut->key() != sequence
			|| !shortcut->parentWidget()->isVisible()) {
			continue;
		}
		if (match) {
			return Result::Err(u"ambiguous shortcut; select a more specific target"_q);
		}
		match = shortcut;
	}
	if (!match) {
		return Result::Err(u"registered shortcut not found"_q);
	}
	// 沿已注册快捷键的事件路径执行，不改变系统键盘或前台窗口。
	QShortcutEvent event(sequence, match->id());
	QApplication::sendEvent(match, &event);
	return Result::Ok(u"sent"_q);
}

[[nodiscard]] Result controlHover(const QStringList &args) {
	if (args.size() != 2 || (args[1] != u"on"_q && args[1] != u"off"_q)) {
		return Result::Err(u"usage: control.hover <objectName | #index> <on|off>"_q);
	}
	const auto button = dynamic_cast<Ui::AbstractButton*>(findControl(args[0]));
	if (!button || !button->isVisible() || button->isDisabled()) {
		return Result::Err(u"visible enabled button not found"_q);
	}
	// 仅设置绘制状态，不点击，也不移动系统光标。
	button->setSynteticOver(args[1] == u"on"_q);
	return Result::Ok(Compact(json{ { "hovered", button->isOver() } }));
}

[[nodiscard]] Result controlRipple(const QStringList &args) {
	if (args.size() != 2 || (args[1] != u"on"_q && args[1] != u"off"_q)) {
		return Result::Err(u"usage: control.ripple <objectName | #index> <on|off>"_q);
	}
	const auto button = dynamic_cast<Ui::RippleButton*>(findControl(args[0]));
	if (!button || !button->isVisible() || button->isDisabled()) {
		return Result::Err(u"visible enabled ripple button not found"_q);
	}
	const auto previous = button->forceRippled();
	button->setForceRippled(args[1] == u"on"_q, anim::type::instant);
	return Result::Ok(Compact(json{
		{ "previousForceRippled", previous },
		{ "forceRippled", button->forceRippled() },
	}));
}

[[nodiscard]] Result controlPointer(const QStringList &args) {
	if (args.size() != 1 && args.size() != 3) {
		return Result::Err(u"usage: control.pointer <objectName | #index> [x y]"_q);
	}
	const auto target = findControl(args[0]);
	if (!target || !target->isVisible() || !target->isEnabled()) {
		return Result::Err(u"visible enabled control not found"_q);
	}
	// 只保留弱引用；合成事件不改变系统光标位置。
	static auto pointed = QPointer<QWidget>();
	const auto chain = [](QWidget *widget) {
		auto result = std::vector<QPointer<QWidget>>();
		for (auto current = widget; current; current = current->parentWidget()) {
			result.emplace_back(current);
			if (current->isWindow()) {
				break;
			}
		}
		return result;
	};
	if (args.size() == 1) {
		for (const auto &widget : chain(pointed.data())) {
			sendIfAlive(widget, QEvent(QEvent::Leave));
		}
		pointed.clear();
		return Result::Ok(u"left"_q);
	}
	auto xOk = false;
	auto yOk = false;
	const auto point = QPoint(args[1].toInt(&xOk), args[2].toInt(&yOk));
	if (!xOk || !yOk || !target->rect().contains(point)) {
		return Result::Err(u"expected coordinates inside the control"_q);
	}
	const auto global = target->mapToGlobal(point);
	const auto root = target->window();
	const auto child = root->childAt(root->mapFromGlobal(global));
	const auto receiver = child ? child : root;
	if (receiver != target && !target->isAncestorOf(receiver)) {
		return Result::Err(u"control is covered at the requested point"_q);
	}
	const auto local = receiver->mapFromGlobal(global);
	if (pointed != receiver) {
		auto previous = chain(pointed.data());
		auto current = chain(receiver);
		while (!previous.empty() && !current.empty()
			&& previous.back() == current.back()) {
			previous.pop_back();
			current.pop_back();
		}
		pointed = receiver;
		for (const auto &widget : previous) {
			sendIfAlive(widget, QEvent(QEvent::Leave));
		}
		// Qt 会先通知外层，再通知命中的子控件，菜单悬停同样依赖这条顺序。
		for (auto i = current.rbegin(); i != current.rend(); ++i) {
			if (const auto widget = i->data()) {
				sendIfAlive(*i, QEnterEvent(widget->mapFromGlobal(global),
					widget->window()->mapFromGlobal(global), global));
			}
		}
	}
	sendIfAlive(pointed, QMouseEvent(QEvent::MouseMove, local, global,
		Qt::NoButton, Qt::NoButton, Qt::NoModifier));
	return Result::Ok(Compact(json{
		{ "receiver", pointed ? pointed->metaObject()->className() : "" },
		{ "point", json{ point.x(), point.y() } },
	}));
}

[[nodiscard]] Result controlWheel(const QStringList &args) {
	const auto options = args.mid(2);
	if (args.size() < 2 || args.size() > 4
		|| ranges::any_of(options, [](const QString &option) {
			return option != u"pixel"_q && option != u"ctrl"_q;
		})) {
		return Result::Err(u"usage: control.wheel <target> <delta> [pixel] [ctrl]"_q);
	}
	const auto target = findControl(args.front());
	auto ok = false;
	const auto delta = args[1].toInt(&ok);
	if (!target || !target->isVisible() || !ok) {
		return Result::Err(u"visible target and integer delta required"_q);
	}
	const auto pixel = options.contains(u"pixel"_q);
	const auto modifiers = options.contains(u"ctrl"_q)
		? Qt::ControlModifier
		: Qt::NoModifier;
	const auto global = target->mapToGlobal(target->rect().center());
	const auto root = target->window();
	const auto child = root->childAt(root->mapFromGlobal(global));
	const auto receiver = child ? child : target;
	if (receiver != target && !target->isAncestorOf(receiver)) {
		return Result::Err(u"control is covered at the requested point"_q);
	}
	const auto local = QPointF(receiver->mapFromGlobal(global));
	const auto touchpad = QPointingDevice(u"Debug touchpad"_q, 0,
		QInputDevice::DeviceType::TouchPad, QPointingDevice::PointerType::Finger,
		QInputDevice::Capability::Position | QInputDevice::Capability::PixelScroll, 1, 0);
	auto event = QWheelEvent(local, global,
		pixel ? QPoint(0, delta) : QPoint(), pixel ? QPoint() : QPoint(0, delta),
		Qt::NoButton, modifiers, pixel ? Qt::ScrollUpdate : Qt::NoScrollPhase, false,
		pixel ? Qt::MouseEventSynthesizedByApplication : Qt::MouseEventNotSynthesized,
		pixel ? &touchpad : QPointingDevice::primaryPointingDevice());
	event.setTimestamp(crl::now());
	QApplication::sendEvent(receiver, &event);
	return Result::Ok(Compact(json{ { "accepted", event.isAccepted() } }));
}

[[nodiscard]] Result controlScroll(const QStringList &args) {
	if (args.isEmpty() || args.size() > 2) {
		return Result::Err(u"usage: control.scroll <objectName | #index> [top]"_q);
	}
	const auto target = findControl(args.front());
	const auto scroll = dynamic_cast<Ui::ElasticScroll*>(target);
	const auto area = dynamic_cast<Ui::ScrollArea*>(target);
	if ((!scroll && !area) || !target->isVisible()) {
		return Result::Err(u"visible scroll area not found"_q);
	}
	const auto describe = [&] {
		return Result::Ok(Compact(json{
			{ "top", scroll ? scroll->scrollTop() : area->scrollTop() },
			{ "maximum", scroll ? scroll->scrollTopMax() : area->scrollTopMax() },
			{ "height", target->height() },
		}));
	};
	if (args.size() == 1) {
		return describe();
	}
	auto ok = false;
	const auto top = args[1].toInt(&ok);
	if (!ok) {
		return Result::Err(u"expected integer scroll position"_q);
	}
	if (scroll) {
		scroll->scrollToY(top);
	} else {
		area->scrollToY(top);
	}
	return describe();
}


[[nodiscard]] Result describeControlValue(QWidget *target) {
	auto data = json{{"name", target->objectName().toStdString()}, {"text", WidgetText(target).toStdString()},
		{"enabled", target->isEnabled()}, {"focused", target->hasFocus()}};
	if (const auto surface = ExtrasUi::FloatingSurface::find(target)) {
		data["surfaceBackdrop"] = surface->hasBackdrop();
		data["surfaceWindowMaterial"] = surface->usesWindowMaterial();
	}
	if (const auto menu = dynamic_cast<Ui::PopupMenu*>(target)) {
		auto phase = Ui::PopupMenu::AnimatePhase::Hidden;
		auto lifetime = rpl::lifetime();
		menu->animatePhaseValue() | rpl::take(1) | rpl::on_next([&](auto value) {
			phase = value;
		}, lifetime);
		const auto focused = QApplication::focusWidget();
		data["animatePhase"] = int(phase);
		data["systemBackdrop"] = menu->systemBackdrop();
		data["windowOpacity"] = menu->windowOpacity();
		data["windowActive"] = menu->isActiveWindow();
		data["focusInside"] = focused
			&& (focused == menu || menu->isAncestorOf(focused));
		data["acceptsFocus"] = !menu->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus);
		data["transparentForInput"] = menu->windowFlags().testFlag(Qt::WindowTransparentForInput);
		data["transparentForMouseEvents"] = menu->testAttribute(Qt::WA_TransparentForMouseEvents);
	}
	if (const auto button = dynamic_cast<Ui::AbstractButton*>(target)) {
		data["hovered"] = button->isOver();
		data["pressed"] = button->isDown();
	}
	if (const auto button = dynamic_cast<Ui::RippleButton*>(target)) {
		data["forceRippled"] = button->forceRippled();
	}
	if (const auto feedback = ExtrasUi::clickFeedbackState(target)) {
		data["clickFeedback"] = {
			{ "mode", feedback->spring ? "spring" : "luminance" },
			{ "scale", feedback->scale },
			{ "brightness", feedback->brightness },
			{ "contrast", feedback->contrast },
		};
	}
	// 只报告控件自己设置的光标，未设置时沿用父控件。
	if (target->testAttribute(Qt::WA_SetCursor)) {
		const auto shape = target->cursor().shape();
		data["cursor"] = (shape == Qt::PointingHandCursor) ? std::string("pointer")
			: (shape == Qt::IBeamCursor) ? std::string("text")
			: (shape == Qt::ArrowCursor) ? std::string("default")
			: std::to_string(int(shape));
	}
	if (const auto footer = dynamic_cast<ChatHelpers::StickersListFooter*>(target)) {
		data["kind"] = "emojiFooter";
		auto items = json::array();
		for (const auto &item : footer->debugItems()) {
			const auto rect = item.rect;
			const auto clip = item.visibleRect;
			items.push_back({
				{ "setId", std::to_string(item.setId) },
				{ "rect", { rect.x(), rect.y(), rect.width(), rect.height() } },
				{ "visibleRect", { clip.x(), clip.y(), clip.width(), clip.height() } },
				{ "label", item.label.toStdString() },
				{ "active", item.active },
			});
		}
		data["items"] = std::move(items);
	} else if (const auto slider = dynamic_cast<Ui::ContinuousSlider*>(target)) {
		data["value"] = slider->value();
		data["kind"] = "slider";
		data["minimum"] = 0;
		data["maximum"] = 1;
	} else if (const auto tabs = dynamic_cast<Ui::DiscreteSlider*>(target)) {
		data["value"] = tabs->activeSection();
		data["kind"] = "tabs";
		data["count"] = tabs->sectionsCount();
		if (const auto settingsTabs = dynamic_cast<Ui::SettingsSlider*>(tabs)) {
			auto sections = json::array();
			for (auto i = 0; i != settingsTabs->sectionsCount(); ++i) {
				const auto rect = settingsTabs->sectionContentRect(i);
				sections.push_back({rect.x(), rect.y(), rect.width(), rect.height()});
			}
			data["contentRects"] = std::move(sections);
		}
	} else if (const auto field = dynamic_cast<Ui::InputField*>(target)) {
		const auto editor = field->rawTextEdit();
		const auto cursor = editor->cursorRect();
		data["value"] = field->getLastText().toStdString();
		data["kind"] = "text";
		data["focused"] = field->hasFocus();
		data["scrollTop"] = field->scrollTop().current();
		data["scrollTopMax"] = field->scrollTopMax();
		data["viewportHeight"] = editor->viewport()->height();
		data["cursorRect"] = json{cursor.x(), cursor.y(), cursor.width(), cursor.height()};
	} else if (const auto line = qobject_cast<QLineEdit*>(target)) {
		data["value"] = line->text().toStdString();
		data["kind"] = "text";
	} else if (const auto rp = dynamic_cast<Ui::RpWidget*>(target); rp && rp->accessibilityState().checkable) {
		data["value"] = rp->accessibilityState().checked;
		data["kind"] = "check";
	} else if (const auto combo = qobject_cast<QComboBox*>(target)) {
		data["value"] = combo->currentIndex();
		data["kind"] = "choice";
		auto choices = json::array();
		for (auto i = 0; i != combo->count(); ++i) choices.push_back(combo->itemText(i).toStdString());
		data["choices"] = choices;
	}
	if (const auto interface = QAccessible::queryAccessibleInterface(target)) {
		data["accessibleValue"] = interface->text(QAccessible::Value).toStdString();
		if (interface->state().selectable) {
			data["selected"] = bool(interface->state().selected);
		}
		auto actions = json::array();
		if (const auto action = interface->actionInterface()) {
			for (const auto &name : action->actionNames()) actions.push_back(name.toStdString());
		}
		data["actions"] = actions;
	}
	return Result::Ok(Compact(data));
}

[[nodiscard]] Result controlGet(const QStringList &args) {
	if (args.size() != 1) return Result::Err(u"usage: control.get <target>"_q);
	const auto target = findControl(args.front());
	if (!target || !target->isVisible()) return Result::Err(u"visible control not found"_q);
	return describeControlValue(target);
}

// 勾选类控件经点击改值；单选框不能直接取消，要选中同组的其他选项。
[[nodiscard]] Result setCheckValue(not_null<Ui::RpWidget*> widget, const QString &value) {
	if (value != u"true"_q && value != u"false"_q) return Result::Err(u"expected true or false"_q);
	const auto checked = (value == u"true"_q);
	if (widget->accessibilityState().checked == checked) return Result::Ok();
	if (!checked && dynamic_cast<Ui::Radiobutton*>(widget.get())) {
		return Result::Err(u"select another radio button to change this value"_q);
	}
	const auto button = dynamic_cast<Ui::AbstractButton*>(widget.get());
	if (!button) return Result::Err(u"control has no click handler"_q);
	activateButton(button);
	return Result::Ok();
}

[[nodiscard]] Result controlSet(const QStringList &args) {
	if (args.size() != 2) return Result::Err(u"usage: control.set <target> <value>"_q);
	const auto target = QPointer<QWidget>(findControl(args[0]));
	if (!target || !target->isVisible() || !target->isEnabled()) {
		return Result::Err(u"visible enabled control not found"_q);
	}
	if (const auto slider = dynamic_cast<Ui::ContinuousSlider*>(target.data())) {
		auto ok = false;
		const auto value = args[1].toDouble(&ok);
		if (!ok || !std::isfinite(value) || value < 0 || value > 1 || slider->isDisabled()) {
			return Result::Err(u"expected an enabled slider and a value between 0 and 1"_q);
		}
		slider->setValueForDebug(value);
	} else if (const auto tabs = dynamic_cast<Ui::DiscreteSlider*>(target.data())) {
		auto ok = false;
		const auto index = args[1].toInt(&ok);
		if (!ok || index < 0 || index >= tabs->sectionsCount()) {
			return Result::Err(u"tab index out of range"_q);
		}
		tabs->setActiveSectionFast(index);
	} else if (const auto field = dynamic_cast<Ui::InputField*>(target.data())) {
		field->setTextWithTags({args[1], {}});
	} else if (const auto line = qobject_cast<QLineEdit*>(target.data())) {
		if (line->isReadOnly()) return Result::Err(u"input is read only"_q);
		line->setText(args[1]);
	} else if (const auto rp = dynamic_cast<Ui::RpWidget*>(target.data()); rp && rp->accessibilityState().checkable) {
		if (auto result = setCheckValue(rp, args[1]); !result.ok) return result;
	} else if (const auto combo = qobject_cast<QComboBox*>(target.data())) {
		auto ok = false;
		const auto index = args[1].toInt(&ok);
		if (!ok || index < 0 || index >= combo->count()) return Result::Err(u"choice index out of range"_q);
		combo->setCurrentIndex(index);
		if (target) Q_EMIT combo->activated(index);
	} else {
		return Result::Err(u"control has no editable value; use control.get or control.click"_q);
	}
	return target ? describeControlValue(target) : Result::Ok(u"control closed after applying the value"_q);
}

[[nodiscard]] Result controlAction(const QStringList &args) {
	if (args.size() != 2) return Result::Err(u"usage: control.action <target> <action>"_q);
	const auto target = findControl(args[0]);
	if (!target || !target->isVisible() || !target->isEnabled()) return Result::Err(u"visible enabled control not found"_q);
	const auto interface = QAccessible::queryAccessibleInterface(target);
	const auto action = interface ? interface->actionInterface() : nullptr;
	if (!action || !action->actionNames().contains(args[1])) return Result::Err(u"action not available; inspect control.get"_q);
	action->doAction(args[1]);
	return Result::Ok();
}


[[nodiscard]] Result controlMouse(const QStringList &args) {
	if (args.size() < 3 || args.size() > 4) return Result::Err(u"usage: control.mouse <target> <x> <y> [left|right|double|press|move|release]"_q);
	const auto target = QPointer<QWidget>(findControl(args[0]));
	if (!target || !target->isVisible() || !target->isEnabled()) return Result::Err(u"visible enabled control not found"_q);
	auto xOk = false;
	auto yOk = false;
	const auto point = QPoint(args[1].toInt(&xOk), args[2].toInt(&yOk));
	const auto mode = args.size() == 4 ? args[3] : u"left"_q;
	const auto dragging = (mode == u"move"_q || mode == u"release"_q);
	if (!xOk || !yOk || (!dragging && !target->rect().contains(point))) return Result::Err(u"expected coordinates inside the control"_q);
	const auto modes = QStringList{ u"left"_q, u"right"_q, u"double"_q, u"press"_q, u"move"_q, u"release"_q };
	if (!modes.contains(mode)) return Result::Err(u"unknown mouse action"_q);
	const auto global = target->mapToGlobal(point);
	const auto root = target->window();
	auto receiver = QPointer<QWidget>(root->childAt(root->mapFromGlobal(global)));
	if (!receiver) receiver = root;
	// 拖动与松开沿用按下时的接收控件，坐标允许越过边界。
	if (dragging) receiver = pressedMouseReceiver ? pressedMouseReceiver : target;
	if (receiver != target && !target->isAncestorOf(receiver)) return Result::Err(u"control is covered at the requested point"_q);
	const auto local = receiver->mapFromGlobal(global);
	const auto button = mode == u"right"_q ? Qt::RightButton : Qt::LeftButton;
	if (mode == u"move"_q) {
		sendIfAlive(receiver, QMouseEvent(QEvent::MouseMove,
			local, global, Qt::NoButton, Qt::LeftButton, Qt::NoModifier));
		return Result::Ok();
	}
	// press 与 release 分开投递，用于验证长按；两次调用之间保持按下状态。
	if (mode != u"release"_q) {
		sendIfAlive(receiver, QMouseEvent(QEvent::MouseButtonPress, local, global, button, button, Qt::NoModifier));
	}
	if (mode == u"press"_q) {
		pressedMouseReceiver = receiver;
		return Result::Ok();
	}
	sendIfAlive(receiver, QMouseEvent(QEvent::MouseButtonRelease, local, global, button, Qt::NoButton, Qt::NoModifier));
	pressedMouseReceiver = nullptr;
	if (mode == u"double"_q) {
		sendIfAlive(receiver, QMouseEvent(QEvent::MouseButtonDblClick, local, global, button, button, Qt::NoModifier));
		sendIfAlive(receiver, QMouseEvent(QEvent::MouseButtonRelease, local, global, button, Qt::NoButton, Qt::NoModifier));
	} else if (mode == u"right"_q) {
		sendIfAlive(receiver, QContextMenuEvent(QContextMenuEvent::Mouse, local, global));
	}
	return Result::Ok();
}

[[nodiscard]] Result controlDropFiles(const QStringList &args) {
	if (args.size() < 2) {
		return Result::Err(u"usage: control.drop-files <target> <path>..."_q);
	}
	const auto session = ActiveSession();
	if (!session || !isSimulationSession(session)) {
		return Result::Err(u"simulation mode is required"_q);
	}
	const auto target = findControl(args[0]);
	if (!target || !target->isVisible() || !target->isEnabled()) {
		return Result::Err(u"visible enabled control not found"_q);
	}
	auto urls = QList<QUrl>();
	for (const auto &path : args.mid(1)) {
		const auto file = QFileInfo(path);
		if (!file.isFile() || !file.isReadable()) {
			return Result::Err(u"expected readable local files"_q);
		}
		urls.push_back(QUrl::fromLocalFile(file.absoluteFilePath()));
	}
	auto mime = QMimeData();
	mime.setUrls(urls);
	const auto center = target->rect().center();
	const auto child = target->childAt(center);
	const auto receiver = QPointer<QWidget>(child ? child : target);
	const auto point = receiver->mapFromGlobal(target->mapToGlobal(center));
	auto enter = QDragEnterEvent(point, Qt::CopyAction, &mime,
		Qt::LeftButton, Qt::NoModifier);
	sendIfAlive(receiver, std::move(enter));
	if (!enter.isAccepted()) {
		return Result::Err(u"control does not accept local file drops"_q);
	}
	auto drop = QDropEvent(point, Qt::CopyAction, &mime,
		Qt::LeftButton, Qt::NoModifier);
	sendIfAlive(receiver, std::move(drop));
	if (!drop.isAccepted()) {
		return Result::Err(u"local file drop was not accepted"_q);
	}
	return Result::Ok(Compact(json{ { "files", urls.size() } }));
}

// 设置卡片页内的文字控件：字号按样式像素换算，左缘相对页面内容区，用于核对字号与缩进。
[[nodiscard]] Result controlFonts(const QStringList &args) {
	if (args.size() > 1) {
		return Result::Err(u"usage: control.fonts [filter]"_q);
	}
	const auto window = controlWindow();
	if (!window) {
		return Result::Err(u"no active window"_q);
	}
	const auto filter = args.isEmpty() ? QString() : args.front();
	const auto scale = style::Scale() / 100.;
	auto items = json::array();
	for (const auto child : window->findChildren<QWidget*>()) {
		const auto page = dynamic_cast<Settings::CardPage*>(child);
		if (!page || !page->isVisible()) {
			continue;
		}
		const auto content = page->content();
		for (const auto widget : content->findChildren<QWidget*>()) {
			if (!widget->isVisibleTo(page)) {
				continue;
			}
			auto font = (const style::font*)nullptr;
			auto textLeft = 0;
			auto kind = "";
			if (const auto label = dynamic_cast<Ui::FlatLabel*>(widget)) {
				font = &label->st().style.font;
				kind = "label";
			} else if (const auto button = dynamic_cast<Ui::SettingsButton*>(widget)) {
				font = &button->st().style.font;
				textLeft = button->st().padding.left();
				kind = "button";
			} else if (const auto checkbox = dynamic_cast<Ui::Checkbox*>(widget)) {
				font = &checkbox->st().style.font;
				textLeft = checkbox->checkRect().x()
					+ checkbox->checkRect().width()
					+ checkbox->st().textPosition.x();
				kind = "checkbox";
			} else {
				continue;
			}
			const auto text = WidgetText(widget).simplified();
			if (text.isEmpty() || (!filter.isEmpty() && !text.contains(filter, Qt::CaseInsensitive))) {
				continue;
			}
			const auto position = widget->mapTo(content, QPoint());
			items.push_back(json{
				{ "kind", kind },
				{ "text", text.left(48).toStdString() },
				{ "px", int(std::round((*font)->f.pixelSize() / scale)) },
				{ "bold", bool((*font)->flags() & style::FontFlag::Bold) },
				{ "left", int(std::round((position.x() + textLeft) / scale)) },
				{ "top", int(std::round(position.y() / scale)) },
				{ "card", Settings::IsInCardGroup(widget) },
			});
		}
	}
	return Result::Ok(Compact(json{ { "items", items } }));
}

} // namespace

QWidget *controlWindow() {
	if (selectedWindow && selectedWindow->isVisible()) {
		return selectedWindow.data();
	}
	selectedWindow.clear();
	const auto window = Core::App().activeWindow();
	return window ? window->widget().get() : nullptr;
}

const HandlerMap &ControlHandlers() {
	static const auto result = HandlerMap{
		{ u"control.list"_q, &ControlList },
		{ u"control.fonts"_q, &controlFonts },
		{ u"control.window"_q, &selectControlWindow },
		{ u"control.click"_q, &ControlClick },
		{ u"control.input"_q, &controlInput },
		{ u"control.scroll"_q, &controlScroll },
		{ u"control.wheel"_q, &controlWheel },
		{ u"control.hover"_q, &controlHover },
		{ u"control.ripple"_q, &controlRipple },
		{ u"control.pointer"_q, &controlPointer },
		{ u"control.key"_q, &controlKey },
		{ u"control.shortcut"_q, &controlShortcut },
		{ u"control.get"_q, &controlGet },
		{ u"control.set"_q, &controlSet },
		{ u"control.action"_q, &controlAction },
		{ u"control.mouse"_q, &controlMouse },
		{ u"control.drop-files"_q, &controlDropFiles },
	};
	return result;
}

} // namespace ExtrasDebug::Commands
#endif // _DEBUG
