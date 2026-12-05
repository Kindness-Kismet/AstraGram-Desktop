#include "extras/ui/settings/settings_appearance.h"

#include "lang_auto.h"
#include "core/file_utilities.h"
#include "main/main_app_config.h"
#include "extras/extras_settings.h"
#include "extras/extras_ui_settings.h"
#include "extras/features/custom_logo/custom_logo.h"
#include "extras/ui/boxes/font_selector.h"
#include "extras/ui/components/avatar_corners_preview.h"
#include "extras/ui/components/drawer_menu.h"
#include "extras/ui/settings/extras_builder.h"
#include "extras/ui/settings/settings_extras_utils.h"
#include "extras/ui/settings/settings_main.h"
#include "inline_bots/bot_attach_web_view.h"
#include "main/main_session.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_extras_icons.h"
#include "styles/style_extras_styles.h"
#include "styles/style_dialogs.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/boxes/single_choice_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

namespace Settings {

using namespace Builder;
using namespace ExtrasBuilder;

namespace {

QString iconPackLabel(ExtrasUiSettings::IconPack pack) {
	using Pack = ExtrasUiSettings::IconPack;
	switch (pack) {
	case Pack::Default: return tr::extras_IconPackDefault(tr::now);
	case Pack::Solar: return u"Solar"_q;
	case Pack::Remix: return u"Remix"_q;
	}
	Unexpected("Invalid icon pack.");
}

void buildIconPack(SectionBuilder &builder) {
	using Pack = ExtrasUiSettings::IconPack;
	const auto controller = builder.controller();
	const auto settings = &ExtrasSettings::getInstance();
	builder.addButton({
		.id = u"extras/iconPack"_q,
		.title = tr::extras_IconPack(),
		.st = &st::settingsButtonNoIcon,
		.label = settings->iconPackValue() | rpl::map(iconPackLabel),
		.onClick = [=] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setObjectName(u"iconPackBox"_q);
				SingleChoiceBox(box, {
					.title = tr::extras_IconPack(),
					.options = {
						iconPackLabel(Pack::Default),
						iconPackLabel(Pack::Solar),
						iconPackLabel(Pack::Remix),
					},
					.initialSelection = static_cast<int>(settings->iconPack()),
					.callback = [=](int index) {
						const auto pack = static_cast<Pack>(index);
						settings->setIconPack(pack);
						if (pack != ExtrasUiSettings::iconPack()) {
							ShowRestartPrompt(controller);
						}
					},
				});
			}));
		},
	});
}

void editAppNameBox(not_null<Ui::GenericBox*> box) {
	box->setObjectName(u"customAppNameBox"_q);
	box->setTitle(tr::extras_CustomAppName());
	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(u"AstraGram"_q),
		ExtrasSettings::getInstance().customAppName()));
	field->setObjectName(u"customAppNameInput"_q);
	field->selectAll();
	box->addRow(object_ptr<Ui::FlatLabel>(
		box, tr::extras_CustomAppNameDescription(), st::boxLabel));
	box->setFocusCallback([=] {
		field->setFocusFast();
	});
	const auto save = [=] {
		ExtrasSettings::getInstance().setCustomAppName(field->getLastText());
		box->closeBox();
	};
	box->addButton(tr::lng_settings_save(), save);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->addLeftButton(tr::extras_BoxActionReset(), [=] {
		field->setText(QString());
		field->setFocusFast();
	});
	field->submits() | rpl::on_next(save, box->lifetime());
}

QString customLogoError(ExtrasFeatures::CustomLogo::ImportError error) {
	using Error = ExtrasFeatures::CustomLogo::ImportError;
	switch (error) {
	case Error::TooLarge: return tr::extras_CustomLogoTooLarge(tr::now);
	case Error::Unreadable: return tr::extras_CustomLogoUnreadable(tr::now);
	case Error::WriteFailed: return tr::extras_CustomLogoWriteFailed(tr::now);
	case Error::None: break;
	}
	Unexpected("Custom logo import error.");
}

void editCustomLogoBox(not_null<Ui::GenericBox*> box) {
	namespace CustomLogo = ExtrasFeatures::CustomLogo;
	auto &settings = ExtrasSettings::getInstance();
	box->setObjectName(u"customLogoBox"_q);
	box->setTitle(tr::extras_CustomLogo());

	// 按左侧文件夹栏按钮的尺寸预览，未设置时显示原图标。
	const auto rail = &st::windowFiltersMainMenu;
	const auto preview = box->addRow(
		object_ptr<Ui::FixedHeightWidget>(box, rail->minHeight));
	const auto cache = preview->lifetime().make_state<QImage>();
	rpl::combine(
		settings.customLogoValue(),
		settings.customLogoTintValue()
	) | rpl::to_empty | rpl::on_next([=] {
		*cache = CustomLogo::prepare(CustomLogo::displaySize(rail->icon));
		preview->update();
	}, preview->lifetime());
	preview->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(preview);
		if (cache->isNull()) {
			rail->icon.paintInCenter(p, preview->rect());
			return;
		}
		const auto size = cache->size() / cache->devicePixelRatio();
		p.drawImage(
			(preview->width() - size.width()) / 2,
			(preview->height() - size.height()) / 2,
			*cache);
	}, preview->lifetime());

	const auto tint = AddButtonWithIcon(
		box->verticalLayout(),
		tr::extras_CustomLogoTint(),
		st::settingsButtonNoIcon);
	tint->setObjectName(u"customLogoTint"_q);
	tint->toggleOn(rpl::single(settings.customLogoTint()))->toggledValue(
	) | rpl::skip(1) | rpl::on_next([](bool enabled) {
		ExtrasSettings::getInstance().setCustomLogoTint(enabled);
	}, tint->lifetime());

	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::extras_CustomLogoDescription(),
		st::boxLabel));

	box->addButton(tr::extras_CustomLogoChoose(), [=] {
		FileDialog::GetOpenPath(
			box.get(),
			tr::extras_CustomLogoChoose(tr::now),
			FileDialog::ImagesOrAllFilter(),
			crl::guard(box, [=](FileDialog::OpenResult &&result) {
				if (result.paths.isEmpty()) {
					return;
				}
				const auto error = CustomLogo::importFile(
					result.paths.front());
				if (error != CustomLogo::ImportError::None) {
					box->showToast(customLogoError(error));
				}
			}));
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	box->addLeftButton(tr::extras_BoxActionReset(), [] {
		CustomLogo::reset();
	});
}

void buildCustomLogo(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/customLogo"_q,
		.title = tr::extras_CustomLogo(),
		.st = &st::settingsButtonNoIcon,
		.label = ExtrasSettings::getInstance().customLogoValue()
			| rpl::map([](const QString &name) {
				return name.isEmpty()
					? tr::extras_CustomLogoDefault(tr::now)
					: tr::extras_CustomLogoCustom(tr::now);
			}),
		.onClick = [=] {
			controller->show(Box(editCustomLogoBox));
		},
	});
}

void buildAppName(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/customAppName"_q,
		.title = tr::extras_CustomAppName(),
		.st = &st::settingsButtonNoIcon,
		.label = ExtrasSettings::getInstance().customAppNameValue()
			| rpl::map([] {
				return ExtrasSettings::getInstance().appDisplayName();
			}),
		.onClick = [=] {
			controller->show(Box(editAppNameBox));
		},
	});
}

bool HasDrawerBots(not_null<Window::SessionController*> controller) {
	// todo: maybe iterate through all accounts
	const auto bots = &controller->session().attachWebView();
	for (const auto &bot : bots->attachBots()) {
		if (!bot.inMainMenu || !bot.media) {
			continue;
		}
		return true;
	}
	return false;
}

void BuildAppIcon(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
#if defined Q_OS_WIN || defined Q_OS_MAC
	builder.addSubsectionTitle({
		.id = u"extras/appIcon"_q,
		.title = tr::extras_AppIconHeader(),
	});
	extras.addSettingToggle({
		.id = u"extras/hideNotificationBadge"_q,
		.title = tr::extras_HideNotificationBadge(),
		.getter = &ExtrasSettings::hideNotificationBadge,
		.setter = &ExtrasSettings::setHideNotificationBadge,
	});
	builder.addSkip();
	builder.addDividerText(tr::extras_HideNotificationBadgeDescription());
	builder.addSkip();
#endif
}

void BuildAvatarCorners(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	auto *settings = &ExtrasSettings::getInstance();
	const auto controller = builder.controller();

	const auto mapRadius = [](int val)
	{
		if (val == 0) {
			return tr::extras_AvatarCornersSquare(tr::now).toUpper();
		}
		if (val == ExtrasUiSettings::kMaxAvatarCorners) {
			return tr::extras_AvatarCornersCircle(tr::now).toUpper();
		}
		return QString::number(val);
	};

	builder.add([=](const WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		const auto container = ctx.container;
		const auto card = IsInCardGroup(container);
		auto title = object_ptr<Ui::FlatLabel>(
			container,
			tr::extras_AvatarCorners(),
			card ? st::settingsCardSubsectionTitle : st::defaultSubsectionTitle);
		const auto titleRaw = title.data();

		const auto badge = Ui::CreateChild<Ui::PaddingWrap<Ui::FlatLabel>>(
			container,
			object_ptr<Ui::FlatLabel>(
				container,
				settings->avatarCornersValue() | rpl::map(mapRadius),
				st::settingsPremiumNewBadge),
			st::extrasBetaBadgePadding);
		badge->show();
		badge->setAttribute(Qt::WA_TransparentForMouseEvents);
		badge->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(badge);
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgActive);
			const auto r = st::extrasBetaBadgePadding.left();
			p.drawRoundedRect(badge->rect(), r, r);
		}, badge->lifetime());

		titleRaw->geometryValue() | rpl::on_next([=](QRect geometry) {
			badge->moveToLeft(
				geometry.x()
					+ titleRaw->textMaxWidth()
					+ st::settingsPremiumNewBadgePosition.x(),
				geometry.y()
					+ (geometry.height() - badge->height()) / 2);
		}, badge->lifetime());

		return {
			.widget = std::move(title),
			.margin = (card
				? st::settingsCardSubsectionTitlePadding
				: st::defaultSubsectionTitlePadding),
		};
	}, [] {
		return SearchEntry{
			.id = u"extras/avatarCorners"_q,
			.title = tr::extras_AvatarCorners(tr::now),
		};
	});

	auto *previewRaw = static_cast<AvatarCornersPreview*>(nullptr);
	builder.add([&](const Builder::WidgetContext &ctx) -> SectionBuilder::WidgetToAdd {
		auto preview = object_ptr<AvatarCornersPreview>(
			ctx.container,
			controller);
		previewRaw = preview.data();
		const auto vMargin = st::settingsButtonNoIcon.padding
			- st::defaultDialogRow.padding;
		return {
			.widget = std::move(preview),
			.margin = QMargins(0, vMargin.top(), 0, vMargin.bottom()),
		};
	});

	extras.addSlider({
		.id = u"extras/avatarCornersSlider"_q,
		.title = rpl::single(QString()),
		.showTitle = false,
		.steps = ExtrasUiSettings::kMaxAvatarCorners + 1,
		.current = settings->avatarCorners(),
		.onChanged = [=](int val) {
			ExtrasSettings::getInstance().setAvatarCorners(val);
			if (previewRaw) {
				previewRaw->update();
			}
		},
		.onFinalChanged = [=](int val) {
			ExtrasSettings::getInstance().setAvatarCorners(val);
			ShowRestartPrompt(controller);
		},
	});

	extras.addSettingToggle({
		.id = u"extras/singleCornerRadius"_q,
		.title = tr::extras_SingleCornerRadius(),
		.getter = &ExtrasSettings::singleCornerRadius,
		.setter = &ExtrasSettings::setSingleCornerRadius,
	});

	builder.addSkip();
	builder.addDividerText(tr::extras_SingleCornerRadiusDescription());
	builder.addSkip();
}

void BuildAppearance(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	auto *settings = &ExtrasSettings::getInstance();

	builder.addSubsectionTitle(tr::extras_CategoryAppearance());
	buildAppName(builder);
	buildCustomLogo(builder);
	buildIconPack(builder);
	extras.addSettingToggle({
		.id = u"extras/smoothScrolling"_q,
		.title = tr::extras_SmoothScrolling(),
		.getter = &ExtrasSettings::smoothScrolling,
		.setter = &ExtrasSettings::setSmoothScrolling,
	});
	builder.addDividerText(tr::extras_SmoothScrollingDescription());

	extras.addSettingToggle({
		.id = u"extras/hidePremiumStatuses"_q,
		.title = tr::extras_HidePremiumStatuses(),
		.getter = &ExtrasSettings::hidePremiumStatuses,
		.setter = &ExtrasSettings::setHidePremiumStatuses,
	});
	extras.addSettingToggle({
		.id = u"extras/hideProxySettingsIcon"_q,
		.title = tr::extras_HideProxySettingsIcon(),
		.getter = &ExtrasSettings::hideProxySettingsIcon,
		.setter = &ExtrasSettings::setHideProxySettingsIcon,
	});
	extras.addSettingToggle({
		.id = u"extras/showDownloadsButtonInHeader"_q,
		.title = tr::extras_ShowDownloadsButtonInHeader(),
		.getter = &ExtrasSettings::showDownloadsButtonInHeader,
		.setter = &ExtrasSettings::setShowDownloadsButtonInHeader,
	});

	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extras/monoFont"_q,
		.title = tr::extras_MonospaceFont(),
		.st = &st::settingsButtonNoIcon,
		.label = rpl::single(
			settings->monoFont().isEmpty()
				? tr::extras_FontDefault(tr::now)
				: settings->monoFont()),
		.onClick = [=] {
			ExtrasUi::FontSelectorBox::Show(
				controller,
				[=](const QString &font) {
					ExtrasSettings::getInstance().setMonoFont(font);
				});
		},
	});

	extras.addSectionDivider();
}

void BuildChatFolders(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_ChatFoldersHeader());

	extras.addSettingToggle({
		.id = u"extras/hideNotificationCounters"_q,
		.altIds = { u"extras/tabCounter"_q },
		.title = tr::extras_HideNotificationCounters(),
		.getter = &ExtrasSettings::hideNotificationCounters,
		.setter = &ExtrasSettings::setHideNotificationCounters,
	});
	extras.addSettingToggle({
		.id = u"extras/hideAllChatsFolder"_q,
		.altIds = { u"extras/hideAllChats"_q },
		.title = tr::extras_HideAllChats(),
		.getter = &ExtrasSettings::hideAllChatsFolder,
		.setter = &ExtrasSettings::setHideAllChatsFolder,
	});

	extras.addSectionDivider();
}

void BuildTrayElements(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_TrayElementsHeader());

	extras.addSettingToggle({
		.id = u"extras/showGhostToggleInTray"_q,
		.title = tr::extras_EnableGhostModeTray(),
		.getter = &ExtrasSettings::showGhostToggleInTray,
		.setter = &ExtrasSettings::setShowGhostToggleInTray,
	});

#if defined Q_OS_WIN || defined Q_OS_MAC
	extras.addSettingToggle({
		.id = u"extras/showStreamerToggleInTray"_q,
		.title = tr::extras_EnableStreamerModeTray(),
		.getter = &ExtrasSettings::showStreamerToggleInTray,
		.setter = &ExtrasSettings::setShowStreamerToggleInTray,
	});
#endif

	extras.addSectionDivider();
}

void BuildDrawerElements(SectionBuilder &builder, ExtrasSectionBuilder &extras) {
	builder.addSubsectionTitle(tr::extras_DrawerElementsHeader());

	const auto addToggle = [&](QString id, ExtrasSectionBuilder::SettingToggleArgs args) {
		const auto button = extras.addSettingToggle(std::move(args));
		if (button) {
			button->setProperty("drawerItem", id);
		}
	};
	const auto rows = builder.scope([&] {
		addToggle(u"myProfile"_q, {
			.id = u"extras/showMyProfileInDrawer"_q,
			.title = tr::lng_menu_my_profile(),
			.getter = &ExtrasSettings::showMyProfileInDrawer,
			.setter = &ExtrasSettings::setShowMyProfileInDrawer,
			.icon = { &st::menuIconProfile },
		});

		const auto controller = builder.controller();
		if (controller && HasDrawerBots(controller)) {
			addToggle(u"bots"_q, {
				.id = u"extras/showBotsInDrawer"_q,
				.title = tr::lng_filters_type_bots(),
				.getter = &ExtrasSettings::showBotsInDrawer,
				.setter = &ExtrasSettings::setShowBotsInDrawer,
				.icon = { &st::menuIconBot },
			});
		}

		addToggle(u"newGroup"_q, {
			.id = u"extras/showNewGroupInDrawer"_q,
			.title = tr::lng_create_group_title(),
			.getter = &ExtrasSettings::showNewGroupInDrawer,
			.setter = &ExtrasSettings::setShowNewGroupInDrawer,
			.icon = { &st::menuIconGroups },
		});
		addToggle(u"newChannel"_q, {
			.id = u"extras/showNewChannelInDrawer"_q,
			.title = tr::lng_create_channel_title(),
			.getter = &ExtrasSettings::showNewChannelInDrawer,
			.setter = &ExtrasSettings::setShowNewChannelInDrawer,
			.icon = { &st::menuIconChannel },
		});
		addToggle(u"contacts"_q, {
			.id = u"extras/showContactsInDrawer"_q,
			.title = tr::lng_menu_contacts(),
			.getter = &ExtrasSettings::showContactsInDrawer,
			.setter = &ExtrasSettings::setShowContactsInDrawer,
			.icon = { &st::menuIconContactsLine },
		});
		addToggle(u"calls"_q, {
			.id = u"extras/showCallsInDrawer"_q,
			.title = tr::lng_menu_calls(),
			.getter = &ExtrasSettings::showCallsInDrawer,
			.setter = &ExtrasSettings::setShowCallsInDrawer,
			.icon = { &st::menuIconPhone },
		});
		addToggle(u"savedMessages"_q, {
			.id = u"extras/showSavedMessagesInDrawer"_q,
			.title = tr::lng_saved_messages(),
			.getter = &ExtrasSettings::showSavedMessagesInDrawer,
			.setter = &ExtrasSettings::setShowSavedMessagesInDrawer,
			.icon = { &st::menuIconSavedMessages },
		});
		addToggle(u"archiveChats"_q, {
			.id = u"extras/showArchiveInDrawer"_q,
			.title = tr::extras_ArchiveChatsInMenu(),
			.getter = &ExtrasSettings::showArchiveInDrawer,
			.setter = &ExtrasSettings::setShowArchiveInDrawer,
			.icon = { &st::menuIconArchive },
		});
		addToggle(u"donation"_q, {
			.id = u"extras/showDonationDetailsInDrawer"_q,
			.title = tr::extras_DonationDetails(),
			.getter = &ExtrasSettings::showDonationDetailsInDrawer,
			.setter = &ExtrasSettings::setShowDonationDetailsInDrawer,
			.icon = { &st::menuIconGiftPremium },
		});
		addToggle(u"nightTheme"_q, {
			.id = u"extras/showNightModeToggleInDrawer"_q,
			.title = tr::lng_menu_night_mode(),
			.getter = &ExtrasSettings::showNightModeToggleInDrawer,
			.setter = &ExtrasSettings::setShowNightModeToggleInDrawer,
			.icon = { &st::menuIconNightMode },
		});
		addToggle(u"ghostMode"_q, {
			.id = u"extras/showGhostToggleInDrawer"_q,
			.title = tr::extras_GhostModeToggle(),
			.getter = &ExtrasSettings::showGhostToggleInDrawer,
			.setter = &ExtrasSettings::setShowGhostToggleInDrawer,
			.icon = { &st::extrasGhostIcon },
		});

#if defined Q_OS_WIN || defined Q_OS_MAC
		addToggle(u"streamerMode"_q, {
			.id = u"extras/showStreamerToggleInDrawer"_q,
			.title = tr::extras_StreamerModeToggle(),
			.getter = &ExtrasSettings::showStreamerToggleInDrawer,
			.setter = &ExtrasSettings::setShowStreamerToggleInDrawer,
			.icon = { &st::extrasStreamerModeMenuIcon },
		});
#endif

		const auto addFixed = [&](QString id, rpl::producer<QString> title,
				const style::icon *icon) {
			const auto button = builder.addButton({
				.id = u"extras/drawer/"_q + id,
				.title = std::move(title),
				.icon = { icon },
			});
			if (button) {
				button->setProperty("drawerItem", id);
			}
		};
		if (controller && controller->session().appConfig().walletAvailable()) {
			addFixed(u"wallet"_q, tr::lng_wallet_menu(), &st::walletMenuIcon);
		}
		addFixed(u"proxy"_q, tr::lng_proxy_settings(), &st::menuIconNetwork);
		addFixed(u"settings"_q, tr::lng_menu_settings(), &st::menuIconSettings);

	});
	if (rows) {
		ExtrasUi::setupDrawerReorder(rows);
	}
	builder.addSkip();
}

const auto kMeta = BuildHelper({
	.id = ExtrasAppearance::Id(),
	.parentId = ExtrasMain::Id(),
	.title = &tr::extras_CategoryAppearance,
	.icon = &st::menuIconPalette,
}, [](SectionBuilder &builder) {
	auto extras = ExtrasSectionBuilder(builder);

	builder.addSkip();
	BuildAppIcon(builder, extras);
	BuildAvatarCorners(builder, extras);
	BuildAppearance(builder, extras);
	BuildChatFolders(builder, extras);
	BuildTrayElements(builder, extras);
	BuildDrawerElements(builder, extras);
	builder.addSkip();
});

} // namespace

rpl::producer<QString> ExtrasAppearance::title() {
	return tr::extras_CategoryAppearance();
}

ExtrasAppearance::ExtrasAppearance(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

void ExtrasAppearance::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	build(content, kMeta.build);
	Ui::ResizeFitChild(this, content);
}

Type ExtrasAppearanceId() {
	return ExtrasAppearance::Id();
}

} // namespace Settings
