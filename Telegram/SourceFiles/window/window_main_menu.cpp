/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_main_menu.h"

#include "api/api_news_feed.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/qt_signal_producer.h"
#include "boxes/connection_box.h"
#include "boxes/contacts_box.h"
#include "boxes/premium_preview_box.h"
#include "calls/group/calls_group_common.h"
#include "calls/calls_box_controller.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/update_channel.h"
#include "data/data_changes.h"
#include "data/data_document_media.h"
#include "data/data_folder.h"
#include "data/data_group_call.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "info/profile/info_profile_badge.h"
#include "info/profile/info_profile_emoji_status_panel.h"
#include "info/profile/info_profile_icon.h"
#include "info/stories/info_stories_widget.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mtproto/mtproto_config.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_calls.h"
#include "settings/sections/settings_information.h"
#include "settings/settings_common.h"
#include "storage/localstorage.h"
#include "storage/storage_account.h"
#include "support/support_templates.h"
#include "tde2e/tde2e_api.h"
#include "tde2e/tde2e_integration.h"
#include "ui/boxes/confirm_box.h"
#include "ui/chat/chat_theme.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/userpic_button.h"
#include "ui/effects/snowflakes.h"
#include "ui/effects/toggle_arrow.h"
#include "ui/text/text_options.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/new_badges.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/vertical_list.h"
#include "wallet/wallet_panel.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_main_menu_helpers.h"
#include "extras/ui/components/drawer_menu.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"

#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

#include <QtGui/QWindow>
#include <QtGui/QScreen>

#include <QtGui/QGuiApplication>
#include <QtGui/QClipboard>

// AyuGram includes
#include "extras/extras_settings.h"
#include "extras/features/window_material/window_material.h"
#include "extras/utils/telegram_helpers.h"
#include "boxes/abstract_box.h"
#include "styles/style_extras_icons.h"
#include "lang_auto.h"
#include "extras/ui/settings/settings_main.h"
#include "extras/ui/boxes/donation_box.h"
#include "styles/style_info.h"

#include <QtWidgets/QGraphicsEffect>


namespace Window {
namespace {

constexpr auto kPlayStatusLimit = 12;

[[nodiscard]] bool CanCheckSpecialEvent() {
	static const auto result = [] {
		const auto now = QDate::currentDate();
		return (now.month() == 12) || (now.month() == 1 && now.day() == 1);
	}();
	return result;
}

[[nodiscard]] bool CheckSpecialEvent() {
	const auto now = QDate::currentDate();
	return (now.month() == 12 && now.day() >= 24)
		|| (now.month() == 1 && now.day() == 1);
}

// 外侧上下两角按 boxRadius 留空；贴窗口一侧的两角移出可见区域，保持直角。
QPainterPath MenuBackgroundPath(QSize size) {
	const auto radius = st::boxRadius;
	auto path = QPainterPath();
	path.addRoundedRect(
		QRect(
			style::RightToLeft() ? 0 : -radius,
			0,
			size.width() + radius,
			size.height()),
		radius,
		radius);
	return path;
}

void FillBackground(QPainter &p, QSize size, bool windowBackdrop) {
	if (windowBackdrop) {
		return;
	}
	auto hq = PainterHighQualityEnabler(p);
	p.fillPath(MenuBackgroundPath(size), st::mainMenuBg);
}

class MainMenuMaterialEffect final : public QGraphicsEffect {
public:
	explicit MainMenuMaterialEffect(not_null<MainMenu*> menu)
	: QGraphicsEffect(menu.get())
	, _menu(menu) {
		_menu->window()->installEventFilter(this);
	}

private:
	bool eventFilter(QObject *object, QEvent *event) override {
		if (event->type() == QEvent::UpdateRequest
			&& isEnabled()
			&& _menu->isVisible()) {
			// 图形效果会扩大局部重绘范围，刷新前先让整块菜单背景失效。
			Ui::ForceFullRepaint(_menu);
		}
		return QGraphicsEffect::eventFilter(object, event);
	}

	void draw(QPainter *p) override {
		const auto backdrop = _menu->windowBackdropColor();
		Expects(backdrop.has_value());
		auto offset = QPoint();
		const auto content = sourcePixmap(Qt::LogicalCoordinates, &offset, NoPad);
		// 前景完整合成后再清除底下的界面，避免子控件重绘擦掉相邻文字。
		p->save();
		{
			auto hq = PainterHighQualityEnabler(*p);
			p->setCompositionMode(QPainter::CompositionMode_Source);
			p->fillPath(MenuBackgroundPath(_menu->size()), *backdrop);
		}
		p->setCompositionMode(QPainter::CompositionMode_SourceOver);
		p->drawPixmap(offset, content);
		p->restore();
	}

	const not_null<MainMenu*> _menu;
};

[[nodiscard]] rpl::producer<TextWithEntities> PreferencesLabel() {
	return tr::extras_Preferences() | rpl::map([](const QString& text) {
		return tr::link(text);
	});
}

// 页脚文字颜色跟随窗口材质，材质下与其他侧栏文字一致。
[[nodiscard]] std::unique_ptr<style::FlatLabel> FooterLabelStyle(
		const style::FlatLabel &st,
		const style::color &fg) {
	auto result = std::make_unique<style::FlatLabel>(st);
	result->textFg = fg;
	return result;
}

} // namespace

class MainMenu::ToggleAccountsButton final : public Ui::AbstractButton {
public:
	ToggleAccountsButton(QWidget *parent);

	[[nodiscard]] int rightSkip() const {
		return st::mainMenuTogglePosition.x()
			+ st::mainMenuCoverMargin
			+ 2 * st::mainMenuToggleSize;
	}

private:
	void paintEvent(QPaintEvent *e) override;
	Ui::Animations::Simple _toggledAnimation;
	bool _toggled = false;

};

class MainMenu::ResetScaleButton final : public Ui::AbstractButton {
public:
	ResetScaleButton(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;

	static constexpr auto kText = "100%";

};

MainMenu::ToggleAccountsButton::ToggleAccountsButton(
	QWidget *parent)
: AbstractButton(parent) {
	auto &settings = Core::App().settings();
	if (Core::App().domain().accounts().size() < 2
		&& settings.mainMenuAccountsShown()) {
		settings.setMainMenuAccountsShown(false);
	}
	settings.mainMenuAccountsShownValue(
	) | rpl::filter([=](bool value) {
		return (_toggled != value);
	}) | rpl::on_next([=](bool value) {
		_toggled = value;
		_toggledAnimation.start(
			[=] { update(); },
			_toggled ? 0. : 1.,
			_toggled ? 1. : 0.,
			st::slideWrapDuration);
	}, lifetime());
	_toggledAnimation.stop();
}

void MainMenu::ToggleAccountsButton::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto path = Ui::ToggleUpDownArrowPath(
		0. + width() - st::mainMenuTogglePosition.x(),
		0. + height() - st::mainMenuTogglePosition.y(),
		st::mainMenuToggleSize,
		st::mainMenuToggleFourStrokes,
		_toggledAnimation.value(_toggled ? 1. : 0.));

	p.fillPath(path, st::windowSubTextFg);

}

MainMenu::ResetScaleButton::ResetScaleButton(QWidget *parent)
: AbstractButton(parent) {
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto width = margin + innerWidth;
	resize(width, st::mainMenuCloudButton.height);
}

void MainMenu::ResetScaleButton::paintEvent(QPaintEvent *e) {
	Painter p(this);

	const auto innerHeight = st::mainMenuCloudSize;
	const auto radius = innerHeight / 2;
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto left = margin / 2;
	const auto top = margin / 2;
	p.setPen(Qt::NoPen);
	p.setBrush(st::mainMenuCloudBg);
	p.drawRoundedRect(left, top, innerWidth, innerHeight, radius, radius);

	st::settingsIconInterfaceScale.paint(
		p,
		left + st::mainMenuResetScaleIconLeft,
		top + ((innerHeight - st::settingsIconInterfaceScale.height()) / 2),
		width(),
		st::mainMenuCloudFg->c);

	p.setFont(st::mainMenuResetScaleFont);
	p.setPen(st::mainMenuCloudFg);
	p.drawText(
		left + st::mainMenuResetScaleLeft,
		top + st::mainMenuResetScaleTop + st::mainMenuResetScaleFont->ascent,
		kText);
}

MainMenu::MainMenu(
	QWidget *parent,
	not_null<SessionController*> controller)
: LayerWidget(parent)
, _controller(controller)
, _footerFg([=] {
	return ExtrasFeatures::WindowMaterial::foregroundColor(
		this,
		st::windowSubTextFg->c);
})
, _userpicButton(
	this,
	_controller->session().user(),
	st::mainMenuUserpic)
, _toggleAccounts(this)
, _setEmojiStatus(this, PreferencesLabel(), st::mainMenuStatusLabel)
, _emojiStatusPanel(std::make_unique<Info::Profile::EmojiStatusPanel>())
, _badge(std::make_unique<Info::Profile::Badge>(
	this,
	st::settingsInfoPeerBadge,
	&controller->session(),
	Info::Profile::BadgeContentForPeer(controller->session().user()),
	_emojiStatusPanel.get(),
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	kPlayStatusLimit,
	Info::Profile::BadgeType::Premium))
, _exteraBadge(std::make_unique<Info::Profile::Badge>(
	this,
	st::infoPeerBadge,
	&controller->session(),
	exteraBadgeTypeFromPeer(controller->session().user()),
	nullptr,
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	0,
	Info::Profile::BadgeType::Extera
		| Info::Profile::BadgeType::ExteraSupporter
		| Info::Profile::BadgeType::ExteraCustom))
, _scroll(this, st::mainMenuScroll)
, _inner(_scroll->setOwnedWidget(
	object_ptr<Ui::VerticalLayout>(_scroll.data())))
, _topShadowSkip(_inner->add(
	object_ptr<Ui::FixedHeightWidget>(_inner.get(), st::lineWidth)))
, _accounts(_inner->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
	_inner.get(),
	object_ptr<Ui::VerticalLayout>(_inner.get()))))
, _menu(_inner->add(
	object_ptr<Ui::VerticalLayout>(_inner.get()),
	{ st::mainMenuContentMargin, 0,
		st::mainMenuContentMargin, 0 }))
, _footer(_inner->add(
	object_ptr<Ui::FixedHeightWidget>(
		_inner.get(),
		st::mainMenuFooterHeight),
	{ 0, 0, 0, 0 }))
, _versionSt(FooterLabelStyle(st::mainMenuVersionLabel, _footerFg.color()))
, _version(AddVersionButton(_footer, *_versionSt)) {
	setObjectName(u"mainMenu"_q);
	const auto material = new MainMenuMaterialEffect(this);
	setGraphicsEffect(material);
	ExtrasFeatures::WindowMaterial::changes(this) | rpl::on_next([=](bool active) {
		material->setEnabled(active);
		_footerFg.refresh();
	}, lifetime());
	_scroll->setObjectName(u"mainMenu.scroll"_q);
	_toggleAccounts->setObjectName(u"mainMenu.accounts"_q);
	_version->setObjectName(u"mainMenu.version"_q);
	_setEmojiStatus->setObjectName(u"mainMenu.preferences"_q);

	setupUserpicButton();
	setupAccountsToggle();
	setupSetEmojiStatus();
	setupAccounts();
	setupArchive();
	setupMenu();
	if (!_controller->session().supportMode()) {
		ExtrasUi::setupDrawerReorder(_menu);
	}

	_nightThemeSwitch.setCallback([this] {
		Expects(_nightThemeToggle != nullptr);

		const auto nightMode = Window::Theme::IsNightMode();
		if (_nightThemeToggle->toggled() != nightMode) {
			Window::Theme::ToggleNightMode();
			Window::Theme::KeepApplied();
		}
	});

	rpl::combine(
		_footer->heightValue(),
		_version->heightValue()
	) | rpl::on_next([=] {
		_version->moveToLeft(st::mainMenuFooterLeft, _footer->height() - st::mainMenuVersionBottom - _version->height());
	}, _footer->lifetime());

	parentResized();

	_version->setClickedCallback([=] {
		static auto clicks = 0;
		static auto last = crl::time(0);
		const auto now = crl::now();
		if (now - last > 10000) {
			clicks = 0;
		}
		last = now;
		const auto count = ++clicks;
		if (count == 20) {
			clicks = 0;
			if (!ExtrasSettings::getInstance().devFeaturesEnabled()) {
				ExtrasSettings::getInstance().setDevFeaturesEnabled(true);
			}
			controller->showToast(tr::extras_DevFeaturesUnlocked(tr::now));
			return;
		}
		// 每 5 次逗一句，其余点击不给反馈，第 20 次才真的解锁。
		if (count % 5 != 0) {
			return;
		}
		const auto hint = (count == 5)
			? tr::extras_DevFeaturesHint1(tr::now)
			: (count == 10)
			? tr::extras_DevFeaturesHint2(tr::now)
			: tr::extras_DevFeaturesHint3(tr::now);
		controller->showToast(hint);
	});

	rpl::combine(
		rpl::single(rpl::empty) | rpl::then(_badge->updated()),
		rpl::single(rpl::empty) | rpl::then(_exteraBadge->updated())
	) | rpl::on_next([=] {
		moveBadge();
		updateControlsGeometry();
	}, lifetime());
	_badge->setPremiumClickCallback([=] {
		chooseEmojiStatus();
	});
	{
		const auto user = controller->session().user();
		_exteraBadge->setPremiumClickCallback(badgeClickHandler(user));
	}

	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	initResetScaleButton();

	if (CanCheckSpecialEvent() && CheckSpecialEvent()) {
		const auto snowLifetime = lifetime().make_state<rpl::lifetime>();
		const auto rebuild = [=] {
			const auto snowRaw = Ui::CreateChild<Ui::RpWidget>(this);
			const auto snow = snowLifetime->make_state<Ui::Snowflakes>(
				[=](const QRect &r) { snowRaw->update(r); });
			snow->setBrush(QColor(230, 230, 230));
			_showFinished.value(
			) | rpl::on_next([=](bool shown) {
				snow->setPaused(!shown);
			}, snowRaw->lifetime());
			snowRaw->paintRequest(
			) | rpl::on_next([=](const QRect &r) {
				auto p = Painter(snowRaw);
				if (!windowBackdropColor()) {
					FillBackground(p, size(), false);
					drawName(p);
				}
				snow->paint(p, snowRaw->rect());
			}, snowRaw->lifetime());
			widthValue(
			) | rpl::on_next([=](int width) {
				snowRaw->setGeometry(0, 0, width, st::mainMenuCoverHeight);
			}, snowRaw->lifetime());
			snowRaw->show();
			snowRaw->lower();
			snowRaw->setAttribute(Qt::WA_TransparentForMouseEvents);
			snowLifetime->add([=] { base::unique_qptr{ snowRaw }; });
		};
		Window::Theme::IsNightModeValue(
		) | rpl::on_next([=](bool isNightMode) {
			snowLifetime->destroy();
			if (isNightMode) {
				rebuild();
			}
		}, lifetime());
	}

	setupSwipe();
}

MainMenu::~MainMenu() = default;

std::optional<QColor> MainMenu::windowBackdropColor() const {
	return ExtrasFeatures::WindowMaterial::isActive(this)
		? std::make_optional(ExtrasFeatures::WindowMaterial::rootTintColor(this))
		: std::nullopt;
}

void MainMenu::moveBadge() {
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	if (!badgeWidth && !exteraBadgeWidth) {
		return;
	}
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	const auto available = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip()
		- reserved;
	const auto nameLeft = st::mainMenuCoverNameLeft;
	const auto nameEnd = nameLeft
		+ std::min(_name.maxWidth(), available);
	if (_badge->widget()) {
		_badge->move(
			nameEnd + nameGap,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
	if (_exteraBadge->widget()) {
		_exteraBadge->move(
			nameEnd + nameGap + badgeWidth,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
}

void MainMenu::setupArchive() {
	using namespace Settings;

	const auto controller = _controller;
	const auto folder = [=] {
		return controller->session().data().folderLoaded(Data::Folder::kId);
	};
	const auto showArchive = [=](Qt::KeyboardModifiers modifiers) {
		const auto f = folder();
		if (!f) {
			return;
		}
		if (modifiers & Qt::ControlModifier) {
			controller->showInNewWindow(Window::SeparateId(
				Window::SeparateType::Archive,
				&controller->session()));
		} else {
			controller->openFolder(f);
		}
		controller->window().hideSettingsAndLayer();
		controller->removeLayerBlackout();
	};
	const auto checkArchive = [=] {
		const auto f = folder();
		return f
			&& (!f->chatsList()->empty() || f->storiesCount() > 0)
			&& ExtrasSettings::getInstance().showArchiveInDrawer();
	};

	const auto wrap = _menu->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			_menu,
			object_ptr<Ui::VerticalLayout>(_menu)));
	wrap->setProperty("drawerItem", u"archiveChats"_q);
	const auto inner = wrap->entity();
	wrap->toggle(checkArchive(), anim::type::instant);

	const auto button = AddButtonWithIcon(
		inner,
		tr::lng_archived_name(),
		st::mainMenuButton,
		{});
	ExtrasUi::addDrawerIcon(button, &st::menuIconArchive);
	ExtrasFeatures::WindowMaterial::watchSurface(button);
	button->setObjectName(u"menu.archiveChats"_q);
	button->setAcceptBoth(true);
	button->clicks(
	) | rpl::on_next([=](Qt::MouseButton which) {
		if (which == Qt::LeftButton) {
			showArchive(button->clickModifiers());
			return;
		}
		if (which != Qt::RightButton) {
			return;
		}
		_contextMenu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		Window::FillDialogsEntryMenu(
			_controller,
			Dialogs::EntryState{
				.key = folder(),
				.section = Dialogs::EntryState::Section::ContextMenu,
			},
			Ui::Menu::CreateAddActionCallback(_contextMenu));
		_contextMenu->popup(QCursor::pos());
	}, button->lifetime());

	const auto now = folder();
	auto folderValue = now
		? (rpl::single(now) | rpl::type_erased)
		: controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::take(1);

	Badge::AddUnread(button, rpl::single(rpl::empty) | rpl::then(std::move(
		folderValue
	) | rpl::map([=](not_null<Data::Folder*> folder) {
		return folder->owner().chatsList(folder)->unreadStateChanges();
	}) | rpl::flatten_latest() | rpl::to_empty) | rpl::map([=] {
		const auto loaded = folder();
		const auto state = loaded
			? loaded->chatListBadgesState()
			: Dialogs::BadgesState();
		return Badge::UnreadBadge{ state.unreadCounter, true };
	}));

	rpl::merge(
		controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::to_empty,
		controller->session().data().stories().sourcesChanged(
			Data::StorySourcesList::Hidden
		)
	) | rpl::on_next([=] {
		const auto isArchiveVisible = checkArchive();
		wrap->toggle(isArchiveVisible, anim::type::normal);
		if (!isArchiveVisible) {
			_contextMenu = nullptr;
		}
		update();
	}, lifetime());
}

void MainMenu::setupUserpicButton() {
	_userpicButton->setClickedCallback([=] { toggleAccounts(); });
	_userpicButton->show();
}

void MainMenu::toggleAccounts() {
	auto &settings = Core::App().settings();
	const auto shown = !settings.mainMenuAccountsShown();
	settings.setMainMenuAccountsShown(shown);
	Core::App().saveSettingsDelayed();
}

void MainMenu::setupAccounts() {
	const auto inner = _accounts->entity();

	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));
	auto events = Settings::SetupAccounts(inner, _controller, true);
	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));

	std::move(
		events.closeRequests
	) | rpl::on_next([=] {
		closeLayer();
	}, inner->lifetime());

	_accounts->toggleOn(Core::App().settings().mainMenuAccountsShownValue());
	_accounts->finishAnimating();
}

void MainMenu::setupAccountsToggle() {
	_toggleAccounts->lower();
	_toggleAccounts->show();
	_toggleAccounts->setAcceptBoth();
	_toggleAccounts->addClickHandler([=](Qt::MouseButton button) {
		if (button == Qt::LeftButton) {
			toggleAccounts();
		}
	});
}

void MainMenu::setupSetEmojiStatus() {
	_setEmojiStatus->overrideLinkClickHandler([=] {
		_controller->showSettings(Settings::ExtrasMain::Id());
	});
}

void MainMenu::parentResized() {
	resize(st::mainMenuWidth, parentWidget()->height());
}

void MainMenu::showFinished() {
	_showFinished = true;

	_controller->checkHighlightControl(
		u"main-menu/emoji-status"_q,
		_setEmojiStatus,
		Settings::SubsectionTitleHighlight());
	_controller->checkHighlightControl(
		u"main-menu/night-mode"_q,
		_nightThemeToggle);
}

void MainMenu::setupMenu() {
	using namespace Settings;

	const auto &settings = ExtrasSettings::getInstance();

	const auto controller = _controller;
	const auto addAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor,
			QString name = {}) {
		const auto button = AddButtonWithIcon(
			_menu,
			std::move(text),
			st::mainMenuButton,
			{});
		ExtrasUi::addDrawerIcon(button, descriptor.icon);
		ExtrasFeatures::WindowMaterial::watchSurface(button);
		// name 是调试服务端的语义寻址标识（control.click menu.xxx），空则不打。
		if (!name.isEmpty()) {
			button->setProperty("drawerItem", name);
			button->setObjectName(u"menu."_q + name);
		}
		return button;
	};
	const auto addBadgedAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor,
			rpl::producer<bool> shown,
			QDate firstPublicReleaseDateWithBadge,
			QString name,
			int badgeExtraDays = 0) {
		const auto result = _menu->add(
			object_ptr<Ui::SlideWrap<Ui::SettingsButton>>(
				_menu,
				CreateButtonWithIcon(
					_menu,
					rpl::duplicate(text),
					st::mainMenuButton,
					{})));
		ExtrasUi::addDrawerIcon(result->entity(), descriptor.icon);
		ExtrasFeatures::WindowMaterial::watchSurface(result->entity());
		result->entity()->setProperty("drawerItem", name);
		result->entity()->setObjectName(u"menu."_q + name);
		Ui::NewBadge::AddAfterButtonText(
			result->entity(),
			std::move(text),
			st::mainMenuButton,
			firstPublicReleaseDateWithBadge,
			badgeExtraDays);
		result->toggleOn(std::move(shown));
		result->finishAnimating();
		return result->entity();
	};
	if (!_controller->session().supportMode()) {
		if (settings.showMyProfileInDrawer()) {
			const auto myProfile = addAction(
				tr::lng_menu_my_profile(),
				{ &st::menuIconProfile },
				u"myProfile"_q);
			myProfile->setClickedCallback([=] {
				controller->showSection(
					Info::Stories::MakeMyProfile(controller->session().user()));
			});
		}

		if (settings.showBotsInDrawer()) {
			SetupMenuBots(_menu, controller, st::windowFg);
		}

		if (settings.showNewGroupInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_group_title(),
			{ &st::menuIconGroups },
			u"newGroup"_q
		), controller, true)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewGroup();
			}
		});

		if (settings.showNewChannelInDrawer())
		AddMyChannelsBox(addAction(
			tr::lng_create_channel_title(),
			{ &st::menuIconChannel },
			u"newChannel"_q
		), controller, false)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewChannel();
			}
		});

		if (settings.showContactsInDrawer())
		addAction(
			tr::lng_menu_contacts(),
			{ &st::menuIconContactsLine },
			u"contacts"_q
		)->setClickedCallback([=] {
			controller->show(PrepareContactsBox(controller));
		});
		if (settings.showCallsInDrawer())
		addAction(
			tr::lng_menu_calls(),
			{ &st::menuIconPhone },
			u"calls"_q
		)->setClickedCallback([=] {
			::Calls::ShowCallsBox(controller);
		});
		if (settings.showSavedMessagesInDrawer())
		addAction(
			tr::lng_saved_messages(),
			{ &st::menuIconSavedMessages },
			u"savedMessages"_q
		)->setClickedCallback([=] {
			controller->showPeerHistory(controller->session().user());
		});

		const auto session = &controller->session();
		addBadgedAction(
			tr::lng_wallet_menu(),
			{ &st::walletMenuIcon },
			session->appConfig().value(
			) | rpl::map([=] {
				return session->appConfig().walletAvailable();
			}) | rpl::distinct_until_changed(),
			QDate(2026, 10, 9),
			u"wallet"_q,
			14
		)->setClickedCallback([=] {
			controller->window().hideSettingsAndLayer();
			Wallet::ShowWallet(session);
		});
		addBadgedAction(
			tr::lng_menu_news(),
			{ &st::menuIconNews },
			Api::NewsAvailableValue(session),
			QDate(2026, 12, 3),
			u"news"_q
		)->setClickedCallback([=] {
			controller->window().hideSettingsAndLayer();
			controller->openNews();
			controller->removeLayerBlackout();
		});
	} else {
		addAction(
			tr::lng_profile_add_contact(),
			{ &st::menuIconProfile }
		)->setClickedCallback([=] {
			controller->showAddContact();
		});
		addAction(
			rpl::single(u"Fix chats order"_q),
			{ &st::menuIconPin }
		)->toggleOn(rpl::single(
			_controller->session().settings().supportFixChatsOrder()
		))->toggledChanges(
		) | rpl::on_next([=](bool fix) {
			_controller->session().settings().setSupportFixChatsOrder(fix);
			_controller->session().saveSettings();
		}, _menu->lifetime());
		addAction(
			rpl::single(u"Reload templates"_q),
			{ &st::menuIconRestore }
		)->setClickedCallback([=] {
			_controller->session().supportTemplates().reload();
		});
	}
	addAction(
		tr::lng_proxy_settings(),
		{ &st::menuIconNetwork },
		u"proxy"_q
	)->setClickedCallback([=] {
		ProxiesBoxController::Show(controller);
	});
	addAction(
		tr::lng_menu_settings(),
		{ &st::menuIconSettings },
		u"settings"_q
	)->setClickedCallback([=] {
		controller->showSettings();
	});
	if (settings.showDonationDetailsInDrawer()) {
		addAction(
			tr::extras_DonationDetails(),
			{ &st::menuIconGiftPremium },
			u"donation"_q
		)->setClickedCallback([=] {
			ExtrasUi::showDonationBox(controller);
		});
	}

	if (settings.showNightModeToggleInDrawer()) {

	_nightThemeToggle = addAction(
		tr::lng_menu_night_mode(),
		{ &st::menuIconNightMode },
		u"nightTheme"_q
	)->toggleOn(_nightThemeSwitches.events_starting_with(
		Window::Theme::IsNightMode()
	));
	_nightThemeToggle->toggledChanges(
	) | rpl::filter([=](bool night) {
		return (night != Window::Theme::IsNightMode());
	}) | rpl::on_next([=](bool night) {
		if (Window::Theme::Background()->editingTheme()) {
			_nightThemeSwitches.fire(!night);
			controller->show(Ui::MakeInformBox(
				tr::lng_theme_editor_cant_change_theme()));
			return;
		}
		const auto weak = base::make_weak(this);
		const auto toggle = [=] {
			if (!weak) {
				Window::Theme::ToggleNightMode();
				Window::Theme::KeepApplied();
			} else {
				_nightThemeSwitch.callOnce(st::mainMenu.itemToggle.duration);
			}
		};
		Window::Theme::ToggleNightModeWithConfirmation(
			&_controller->window(),
			toggle);
	}, _nightThemeToggle->lifetime());
	Core::App().settings().systemDarkModeValue(
	) | rpl::on_next([=](std::optional<bool> darkMode) {
		const auto darkModeEnabled
			= Core::App().settings().systemDarkModeEnabled();
		if (darkModeEnabled && darkMode.has_value()) {
			_nightThemeSwitches.fire_copy(*darkMode);
		}
	}, _nightThemeToggle->lifetime());

	}

	if (settings.showGhostToggleInDrawer()) {
		auto ghostActiveChanges = ExtrasSettings::ghost(
			&_controller->session()).ghostModeActiveValue();

		const auto ghostModeToggle = addAction(
			tr::extras_GhostModeToggle(),
			{&st::extrasGhostIcon},
			u"ghostMode"_q
		)->toggleOn(std::move(ghostActiveChanges));

		ghostModeToggle->toggledChanges(
		) | rpl::on_next(
			[controller = _controller](bool ghostMode)
			{
				auto &ghost = ExtrasSettings::ghost(&controller->session());
				ghost.setGhostModeEnabled(ghostMode);
			},
			ghostModeToggle->lifetime());
	}

	if (settings.showStreamerToggleInDrawer()) {
		const auto streamerModeToggle = addAction(
			tr::extras_StreamerModeToggle(),
			{&st::extrasStreamerModeMenuIcon},
			u"streamerMode"_q
		)->toggleOn(ExtrasSettings::streamer(&_controller->session()).enabledValue());

		streamerModeToggle->toggledChanges(
		) | rpl::on_next(
			[=](bool enabled)
			{
				ExtrasSettings::streamer(&_controller->session()).setEnabled(enabled);
			},
			streamerModeToggle->lifetime());
	}
}

void MainMenu::resizeEvent(QResizeEvent *e) {
	_inner->resizeToWidth(width());
	updateControlsGeometry();
}

void MainMenu::updateControlsGeometry() {
	_userpicButton->moveToLeft(
		st::mainMenuUserpicLeft,
		st::mainMenuUserpicTop);
	if (_resetScaleButton) {
		_resetScaleButton->moveToRight(0, 0);
	}
	_toggleAccounts->setGeometry(
		st::mainMenuCoverMargin,
		st::mainMenuCoverMargin,
		width() - 2 * st::mainMenuCoverMargin,
		st::mainMenuCoverHeight - 2 * st::mainMenuCoverMargin);
	_setEmojiStatus->resizeToWidth(width()
		- st::mainMenuCoverStatusLeft
		- _toggleAccounts->rightSkip());
	_setEmojiStatus->moveToLeft(
		st::mainMenuCoverStatusLeft,
		st::mainMenuCoverStatusTop,
		width());
	const auto top = st::mainMenuCoverHeight - st::lineWidth;
	_scroll->setGeometry(0, top, width(), height() - top);
}

void MainMenu::chooseEmojiStatus() {
	if (_controller->showFrozenError()) {
		return;
	} else if (const auto widget = _badge->widget()) {
		setupEmojiStatusDismiss();
		_emojiStatusPanel->show(_controller, widget, _badge->sizeTag());
	} else {
		ShowPremiumPreviewBox(_controller, PremiumFeature::EmojiStatus);
	}
}

void MainMenu::setupEmojiStatusDismiss() {
	if (_emojiStatusDismissSetup) {
		return;
	}
	_emojiStatusDismissSetup = true;

	base::install_event_filter(this, parentWidget(), [=](
			not_null<QEvent*> e) {
		if (e->type() != QEvent::MouseButtonPress
			|| !_emojiStatusPanel->shown()) {
			return base::EventFilterResult::Continue;
		}
		_emojiStatusPanel->hideAnimated();
		return base::EventFilterResult::Cancel;
	});
}

bool MainMenu::eventHook(QEvent *event) {
	const auto type = event->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd
		|| type == QEvent::TouchCancel) {
		QGuiApplication::sendEvent(_inner, event);
	}
	return RpWidget::eventHook(event);
}

void MainMenu::hideEvent(QHideEvent *e) {
	_emojiStatusPanel->hideFast();
}

void MainMenu::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	const auto clip = e->rect();
	const auto cover = QRect(0, 0, width(), st::mainMenuCoverHeight);

	FillBackground(p, size(), windowBackdropColor().has_value());
	if (cover.intersects(clip)) {
		drawName(p);
	}
}

void MainMenu::drawName(Painter &p) {
	const auto widthText = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip();

	const auto user = _controller->session().user();
	if (_nameVersion < user->nameVersion()) {
		_nameVersion = user->nameVersion();
		_name.setText(
			st::semiboldTextStyle,
			user->name(),
			Ui::NameTextOptions());
		moveBadge();
	}
	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	_name.drawLeftElided(
		p,
		st::mainMenuCoverNameLeft,
		st::mainMenuCoverNameTop,
		widthText - reserved,
		width());
}

void MainMenu::initResetScaleButton() {
	_controller->widget()->screenValue(
	) | rpl::map([](not_null<QScreen*> screen) {
		return rpl::single(
			screen->availableGeometry()
		) | rpl::then(
			base::qt_signal_producer(
				screen.get(),
				&QScreen::availableGeometryChanged
			)
		);
	}) | rpl::flatten_latest(
	) | rpl::map([](QRect available) {
		return (available.width() >= st::windowMinWidth)
			&& (available.height() >= st::windowMinHeight);
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=](bool good) {
		if (good) {
			_resetScaleButton.destroy();
		} else {
			_resetScaleButton.create(this);
			_resetScaleButton->addClickHandler([] {
				cSetConfigScale(style::kScaleDefault);
				Local::writeSettings();
				Core::Restart();
			});
			_resetScaleButton->show();
			updateControlsGeometry();
		}
	}, lifetime());
}

OthersUnreadState OtherAccountsUnreadStateCurrent(
		not_null<Main::Account*> current) {
	const auto &domain = Core::App().domain();
	auto counter = 0;
	auto allMuted = true;
	for (const auto &[index, account] : domain.accounts()) {
		if (account.get() == current) {
			continue;
		} else if (const auto session = account->maybeSession()) {
			counter += session->data().unreadWithMentionsBadge();
			if (!session->data().unreadWithMentionsBadgeMuted()) {
				allMuted = false;
			}
		}
	}
	return {
		.count = counter,
		.allMuted = allMuted,
	};
}

rpl::producer<OthersUnreadState> OtherAccountsUnreadState(
		not_null<Main::Account*> current) {
	return rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::map([=] {
		return OtherAccountsUnreadStateCurrent(current);
	});
}

base::EventFilterResult MainMenu::redirectToInnerChecked(not_null<QEvent*> e) {
	if (_insideEventRedirect) {
		return base::EventFilterResult::Continue;
	}
	const auto weak = base::make_weak(this);
	_insideEventRedirect = true;
	QGuiApplication::sendEvent(_inner, e);
	if (weak) {
		_insideEventRedirect = false;
	}
	return base::EventFilterResult::Cancel;
}

void MainMenu::setupSwipe() {
	const auto outer = _controller->widget()->body();
	base::install_event_filter(this, outer, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel) {
			return redirectToInnerChecked(e);
		} else if (type == QEvent::Wheel) {
			const auto w = static_cast<QWheelEvent*>(e.get());
			const auto d = Ui::ScrollDeltaF(w);
			if (std::abs(d.x()) > std::abs(d.y())) {
				return redirectToInnerChecked(e);
			}
		}
		return base::EventFilterResult::Continue;
	});
	const auto handles = outer->testAttribute(Qt::WA_AcceptTouchEvents);
	if (!handles) {
		outer->setAttribute(Qt::WA_AcceptTouchEvents);
		lifetime().add([=] {
			outer->setAttribute(Qt::WA_AcceptTouchEvents, false);
		});
	}

	auto update = [=](Ui::Controls::SwipeContextData data) {
		if (data.translation < 0) {
			if (!_swipeBackData.callback) {
				_swipeBackData = Ui::Controls::SetupSwipeBack(
					this,
					[=]() -> std::pair<QColor, QColor> {
						return {
							st::historyForwardChooseBg->c,
							st::historyForwardChooseFg->c,
						};
					});
			}
			_swipeBackData.callback(data);
			return;
		} else if (_swipeBackData.lifetime) {
			_swipeBackData = {};
		}
	};

	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		if (data.direction != Qt::LeftToRight) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		if (_emojiStatusPanel && _emojiStatusPanel->hasFocus()) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
			closeLayer();
		});
	};

	Ui::Controls::SetupSwipeHandler({
		.widget = _inner,
		.scroll = _scroll.data(),
		.update = std::move(update),
		.init = std::move(init),
	});
}

} // namespace Window
