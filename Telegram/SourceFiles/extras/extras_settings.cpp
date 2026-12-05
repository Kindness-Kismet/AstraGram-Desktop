#include "extras/extras_settings.h"

#include "extras/extras_ui_settings.h"
#include "extras/extras_worker.h"
#include "extras/utils/telegram_helpers.h"
#include "extras/features/custom_logo/custom_logo.h"
#include "core/application.h"
#include "features/filters/filters_cache_controller.h"
#include "features/translator/extras_translator.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "platform/platform_translate_provider.h"
#include "storage/details/storage_file_utilities.h"
#include "rpl/combine.h"
#include "ui/chat/chat_style_radius.h"
#include "window/window_controller.h"
#include "lang_auto.h"
#include "tray.h"

#include <QApplication>
#include <crl/crl_on_main.h>
#include <fstream>

using json = nlohmann::json;

namespace {

bool batchUpdating = false;
bool batchDirty = false;

std::vector<QString> normalizeDrawerOrder(std::vector<QString> order) {
	const auto defaults = std::vector<QString>{
		u"archiveChats"_q, u"myProfile"_q, u"bots"_q,
		u"newGroup"_q, u"newChannel"_q, u"contacts"_q, u"calls"_q,
		u"savedMessages"_q, u"wallet"_q, u"proxy"_q, u"settings"_q,
		u"donation"_q, u"nightTheme"_q, u"ghostMode"_q, u"streamerMode"_q,
	};
	auto result = std::vector<QString>();
	for (const auto &id : order) {
		if (ranges::contains(defaults, id) && !ranges::contains(result, id)) {
			result.push_back(id);
		}
	}
	for (const auto &id : defaults) {
		if (!ranges::contains(result, id)) {
			result.push_back(id);
		}
	}
	return result;
}

QString getSettingsPath() {
	return cWorkingDir() + u"tdata/extras_settings.json"_q;
}

void saveSettings(Fn<void(bool)> done = {}) {
	const json data = ExtrasSettings::getInstance();
	Storage::details::WriteFile(
		getSettingsPath(),
		QByteArray::fromStdString(data.dump(4)),
		std::move(done));
}

void repaintApp() {
	for (QWidget *widget : QApplication::allWidgets()) {
		widget->update();
	}
}

} // namespace

GhostModeAccountSettings::GhostModeAccountSettings(uint64 userId)
: _userId(userId) {
	Expects(userId != 0);
	rpl::combine(
		_sendReadMessages.value(),
		_sendReadMessagesLocked.value(),
		_sendReadStories.value(),
		_sendReadStoriesLocked.value(),
		_sendOnlinePackets.value(),
		_sendOnlinePacketsLocked.value(),
		_sendUploadProgress.value(),
		_sendUploadProgressLocked.value(),
		_sendOfflinePacketAfterOnline.value(),
		_sendOfflinePacketAfterOnlineLocked.value()
	) | rpl::on_next([=](
			bool readMsg, bool readMsgLocked,
			bool readStories, bool readStoriesLocked,
			bool online, bool onlineLocked,
			bool upload, bool uploadLocked,
			bool offline, bool offlineLocked) {
		_ghostModeActive = (readMsgLocked || !readMsg)
			&& (readStoriesLocked || !readStories)
			&& (onlineLocked || !online)
			&& (uploadLocked || !upload)
			&& (offlineLocked || offline);
	}, _lifetime);
}

void GhostModeAccountSettings::setSendReadMessages(bool val) {
	if (_sendReadMessages.current() == val) return;
	_sendReadMessages = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendReadStories(bool val) {
	if (_sendReadStories.current() == val) return;
	_sendReadStories = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendOnlinePackets(bool val) {
	if (_sendOnlinePackets.current() == val) return;
	_sendOnlinePackets = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendUploadProgress(bool val) {
	if (_sendUploadProgress.current() == val) return;
	_sendUploadProgress = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendOfflinePacketAfterOnline(bool val) {
	if (_sendOfflinePacketAfterOnline.current() == val) return;
	_sendOfflinePacketAfterOnline = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setMarkReadAfterAction(bool val) {
	if (_markReadAfterAction.current() == val) return;
	_markReadAfterAction = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setUseScheduledMessages(bool val) {
	if (_useScheduledMessages.current() == val) return;
	_useScheduledMessages = val;
	ExtrasSettings::save();
}

bool GhostModeAccountSettings::shouldSendWithoutSound() const {
	switch (_sendWithoutSound.current()) {
	case SendWithoutSoundOption::Never:
		return false;
	case SendWithoutSoundOption::InGhostMode:
		return isGhostModeActive();
	case SendWithoutSoundOption::Always:
		return true;
	}
	Unexpected("Value in GhostModeAccountSettings::shouldSendWithoutSound.");
}

void GhostModeAccountSettings::setSendWithoutSound(
		SendWithoutSoundOption val) {
	if (_sendWithoutSound.current() == val) return;
	_sendWithoutSound = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSuggestGhostModeBeforeViewingStory(bool val) {
	if (_suggestGhostModeBeforeViewingStory.current() == val) return;
	_suggestGhostModeBeforeViewingStory = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setGhostModeEnabled(bool val) {
	if (!_sendReadMessagesLocked.current()) _sendReadMessages = !val;
	if (!_sendReadStoriesLocked.current()) _sendReadStories = !val;
	if (!_sendOnlinePacketsLocked.current()) _sendOnlinePackets = !val;
	if (!_sendUploadProgressLocked.current()) _sendUploadProgress = !val;
	if (!_sendOfflinePacketAfterOnlineLocked.current()) _sendOfflinePacketAfterOnline = val;
	ExtrasSettings::save();

	if (!val) {
		return;
	}
	if (const auto session = getSession(_userId)) {
		ExtrasWorker::markAsOnline(session);
	}
}

void GhostModeAccountSettings::setSendReadMessagesLocked(bool val) {
	if (_sendReadMessagesLocked.current() == val) return;
	_sendReadMessagesLocked = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendReadStoriesLocked(bool val) {
	if (_sendReadStoriesLocked.current() == val) return;
	_sendReadStoriesLocked = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendOnlinePacketsLocked(bool val) {
	if (_sendOnlinePacketsLocked.current() == val) return;
	_sendOnlinePacketsLocked = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendUploadProgressLocked(bool val) {
	if (_sendUploadProgressLocked.current() == val) return;
	_sendUploadProgressLocked = val;
	ExtrasSettings::save();
}

void GhostModeAccountSettings::setSendOfflinePacketAfterOnlineLocked(bool val) {
	if (_sendOfflinePacketAfterOnlineLocked.current() == val) return;
	_sendOfflinePacketAfterOnlineLocked = val;
	ExtrasSettings::save();
}

void to_json(nlohmann::json &j, const GhostModeAccountSettings &s) {
	j = nlohmann::json{
		{"sendReadMessages", s._sendReadMessages.current()},
		{"sendReadStories", s._sendReadStories.current()},
		{"sendOnlinePackets", s._sendOnlinePackets.current()},
		{"sendUploadProgress", s._sendUploadProgress.current()},
		{"sendOfflinePacketAfterOnline", s._sendOfflinePacketAfterOnline.current()},
		{"markReadAfterAction", s._markReadAfterAction.current()},
		{"useScheduledMessages", s._useScheduledMessages.current()},
		{"sendWithoutSound", s._sendWithoutSound.current()},
		{"suggestGhostModeBeforeViewingStory", s._suggestGhostModeBeforeViewingStory.current()},
		{"sendReadMessagesLocked", s._sendReadMessagesLocked.current()},
		{"sendReadStoriesLocked", s._sendReadStoriesLocked.current()},
		{"sendOnlinePacketsLocked", s._sendOnlinePacketsLocked.current()},
		{"sendUploadProgressLocked", s._sendUploadProgressLocked.current()},
		{"sendOfflinePacketAfterOnlineLocked", s._sendOfflinePacketAfterOnlineLocked.current()}
	};
}

void from_json(const nlohmann::json &j, GhostModeAccountSettings &s) {
	s._sendReadMessages = j.value("sendReadMessages", true);
	s._sendReadStories = j.value("sendReadStories", true);
	s._sendOnlinePackets = j.value("sendOnlinePackets", true);
	s._sendUploadProgress = j.value("sendUploadProgress", true);
	s._sendOfflinePacketAfterOnline = j.value("sendOfflinePacketAfterOnline", false);
	s._markReadAfterAction = j.value("markReadAfterAction", true);
	s._useScheduledMessages = j.value("useScheduledMessages", false);
	const auto sendWithoutSound = j.find("sendWithoutSound");
	s._sendWithoutSound = (sendWithoutSound == j.end())
		? SendWithoutSoundOption::Never
		: sendWithoutSound->is_boolean()
		? (sendWithoutSound->get<bool>()
			? SendWithoutSoundOption::Always
			: SendWithoutSoundOption::Never)
		: sendWithoutSound->get<SendWithoutSoundOption>();
	s._suggestGhostModeBeforeViewingStory = j.value("suggestGhostModeBeforeViewingStory", true);
	s._sendReadMessagesLocked = j.value("sendReadMessagesLocked", false);
	s._sendReadStoriesLocked = j.value("sendReadStoriesLocked", false);
	s._sendOnlinePacketsLocked = j.value("sendOnlinePacketsLocked", false);
	s._sendUploadProgressLocked = j.value("sendUploadProgressLocked", false);
	s._sendOfflinePacketAfterOnlineLocked = j.value("sendOfflinePacketAfterOnlineLocked", false);
}

void MessageShotSettings::setShowBackground(bool val) {
	if (_showBackground.current() == val) return;
	_showBackground = val;
	ExtrasSettings::save();
}

void MessageShotSettings::setShowDate(bool val) {
	if (_showDate.current() == val) return;
	_showDate = val;
	ExtrasSettings::save();
}

void MessageShotSettings::setShowReactions(bool val) {
	if (_showReactions.current() == val) return;
	_showReactions = val;
	ExtrasSettings::save();
}

void MessageShotSettings::setShowHeaderDecorations(bool val) {
	if (_showHeaderDecorations.current() == val) return;
	_showHeaderDecorations = val;
	ExtrasSettings::save();
}

void MessageShotSettings::setShowColorfulReplies(bool val) {
	if (_showColorfulReplies.current() == val) return;
	_showColorfulReplies = val;
	ExtrasSettings::save();
}

void MessageShotSettings::setRevealSpoilers(bool val) {
	if (_revealSpoilers.current() == val) return;
	_revealSpoilers = val;
	ExtrasSettings::save();
}

bool MessageShotSettings::isCloudThemeEmpty() const {
	return !_cloudThemeId.current()
		&& !_cloudThemeAccessHash.current()
		&& !_cloudThemeDocumentId.current()
		&& _cloudThemeTitle.current().isEmpty();
}

void MessageShotSettings::clearCloudThemeData() {
	_cloudThemeId = uint64(0);
	_cloudThemeAccessHash = uint64(0);
	_cloudThemeDocumentId = uint64(0);
	_cloudThemeTitle = QString();
	_cloudThemeAccountId = uint64(0);
}

void MessageShotSettings::setEmbeddedTheme(int type, uint32 accentColor) {
	if (_embeddedThemeType.current() == type
		&& _embeddedThemeAccentColor.current() == accentColor
		&& isCloudThemeEmpty()) {
		return;
	}
	_embeddedThemeType = type;
	_embeddedThemeAccentColor = accentColor;
	clearCloudThemeData();
	ExtrasSettings::save();
}

void MessageShotSettings::setCloudTheme(uint64 accountId, uint64 id, uint64 accessHash, uint64 documentId, const QString &title) {
	if (_embeddedThemeType.current() == -1
		&& _embeddedThemeAccentColor.current() == 0
		&& _cloudThemeAccountId.current() == accountId
		&& _cloudThemeId.current() == id
		&& _cloudThemeAccessHash.current() == accessHash
		&& _cloudThemeDocumentId.current() == documentId
		&& _cloudThemeTitle.current() == title) {
		return;
	}
	_embeddedThemeType = -1;
	_embeddedThemeAccentColor = uint32(0);
	_cloudThemeAccountId = accountId;
	_cloudThemeId = id;
	_cloudThemeAccessHash = accessHash;
	_cloudThemeDocumentId = documentId;
	_cloudThemeTitle = title;
	ExtrasSettings::save();
}

void MessageShotSettings::clearTheme() {
	if (_embeddedThemeType.current() == -1
		&& _embeddedThemeAccentColor.current() == 0
		&& isCloudThemeEmpty()) {
		return;
	}
	_embeddedThemeType = -1;
	_embeddedThemeAccentColor = uint32(0);
	clearCloudThemeData();
	ExtrasSettings::save();
}

void to_json(nlohmann::json &j, const MessageShotSettings &s) {
	j = nlohmann::json{
		{"showBackground", s._showBackground.current()},
		{"showDate", s._showDate.current()},
		{"showReactions", s._showReactions.current()},
		{"showHeaderDecorations", s._showHeaderDecorations.current()},
		{"showColorfulReplies", s._showColorfulReplies.current()},
		{"revealSpoilers", s._revealSpoilers.current()},
		{"embeddedThemeType", s._embeddedThemeType.current()},
		{"embeddedThemeAccentColor", s._embeddedThemeAccentColor.current()},
		{"cloudThemeId", s._cloudThemeId.current()},
		{"cloudThemeAccessHash", s._cloudThemeAccessHash.current()},
		{"cloudThemeDocumentId", s._cloudThemeDocumentId.current()},
		{"cloudThemeTitle", s._cloudThemeTitle.current()},
		{"cloudThemeAccountId", s._cloudThemeAccountId.current()},
	};
}

void from_json(const nlohmann::json &j, MessageShotSettings &s) {
	s._showBackground = j.value("showBackground", true);
	s._showDate = j.value("showDate", false);
	s._showReactions = j.value("showReactions", false);
	s._showHeaderDecorations = j.value("showHeaderDecorations", true);
	s._showColorfulReplies = j.value("showColorfulReplies", true);
	s._revealSpoilers = j.value("revealSpoilers", true);
	s._embeddedThemeType = j.value("embeddedThemeType", j.value("themeType", -1));
	s._embeddedThemeAccentColor = j.value("embeddedThemeAccentColor", j.value("themeAccentColor", uint32(0)));
	s._cloudThemeId = j.value("cloudThemeId", uint64(0));
	s._cloudThemeAccessHash = j.value("cloudThemeAccessHash", uint64(0));
	s._cloudThemeDocumentId = j.value("cloudThemeDocumentId", uint64(0));
	s._cloudThemeTitle = j.value("cloudThemeTitle", QString());
	s._cloudThemeAccountId = j.value("cloudThemeAccountId", uint64(0));
}

ExtrasSettings::ExtrasSettings()
: _messageBubbleRadius(Ui::kBubbleRadiusSliderMax)
, _editedMark(Core::IsAppLaunched() ? tr::lng_edited(tr::now) : QString("edited"))
, _drawerOrder(normalizeDrawerOrder({})) {
}

ExtrasSettings &ExtrasSettings::getInstance() {
	static ExtrasSettings instance;
	return instance;
}

void ExtrasSettings::load() {
	auto &settings = getInstance();
	std::ifstream file(getSettingsPath().toStdString());
	if (!file.good()) {
		if (Ui::TakeLegacySmallBubbleRadius()) {
			settings._messageBubbleRadius = Ui::kBubbleRadiusSliderMidpoint;
			settings.validate();
			save();
		}
		return;
	}

	auto hasBubbleRadius = false;
	try {
		json p;
		file >> p;
		file.close();
		hasBubbleRadius = p.contains("messageBubbleRadius");

		try {
			from_json(p, settings);
		} catch (...) {
			LOG(("ExtrasSettings: failed to parse settings file"));
		}
	} catch (...) {
		LOG(("ExtrasSettings: failed to read settings file (not json-like)"));
	}

	const auto legacySmallBubbleRadius = Ui::TakeLegacySmallBubbleRadius();
	const auto migrateBubbleRadius = !hasBubbleRadius
		&& legacySmallBubbleRadius;
	if (migrateBubbleRadius) {
		settings._messageBubbleRadius = Ui::kBubbleRadiusSliderMidpoint;
	}

	settings.validate();
	if (migrateBubbleRadius) {
		save();
	}
}

void ExtrasSettings::save() {
	if (batchUpdating) {
		batchDirty = true;
		return;
	}
	saveSettings();
}

void ExtrasSettings::beginBatchUpdate() {
	Expects(!batchUpdating);
	batchUpdating = true;
	batchDirty = false;
}

void ExtrasSettings::endBatchUpdate(Fn<void(bool)> done) {
	Expects(batchUpdating);
	batchUpdating = false;
	if (!base::take(batchDirty)) {
		if (done) {
			crl::on_main([done = std::move(done)] { done(true); });
		}
		return;
	}
	saveSettings(std::move(done));
}

void ExtrasSettings::reset() {
	auto &settings = getInstance();
	auto accounts = std::move(settings._ghostAccounts);
	auto streamers = std::move(settings._streamerAccounts);
	settings = ExtrasSettings();
	for (const auto &[id, account] : accounts) {
		from_json(json(GhostModeAccountSettings(id)), *account);
	}
	settings._ghostAccounts = std::move(accounts);
	for (const auto &[id, account] : streamers) {
		from_json(json::object(), *account);
	}
	settings._streamerAccounts = std::move(streamers);
	save();
}

GhostModeAccountSettings &ExtrasSettings::ghost(not_null<Main::Session*> session) {
	return ghost(session->userId().bare);
}

GhostModeAccountSettings &ExtrasSettings::ghost(uint64 userId) {
	Expects(userId != 0);
	auto &settings = getInstance();
	auto it = settings._ghostAccounts.find(userId);
	if (it == settings._ghostAccounts.end()) {
		auto account = std::make_unique<GhostModeAccountSettings>(userId);
		if (settings._initialGhostSettings) {
			settings._initialGhostSettings->get_to(*account);
		}
		it = settings._ghostAccounts.emplace(userId, std::move(account)).first;
	}

	return *it->second;
}

void ExtrasSettings::finishGhostAccountInitialization() {
	auto &settings = getInstance();
	if (!settings._initialGhostSettings) {
		return;
	}
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (const auto session = account->maybeSession()) {
			(void)ghost(session);
		}
	}
	settings._initialGhostSettings.reset();
	save();
}

StreamerModeAccountSettings &ExtrasSettings::streamer(not_null<Main::Session*> session) {
	return streamer(session->userId().bare);
}

StreamerModeAccountSettings &ExtrasSettings::streamer(uint64 userId) {
	Expects(userId != 0);
	auto &settings = getInstance();
	auto &account = settings._streamerAccounts[userId];
	if (!account) {
		account = std::make_unique<StreamerModeAccountSettings>();
		if (settings._initialStreamerEnabled) {
			from_json(json{ { "enabled", *settings._initialStreamerEnabled } }, *account);
		}
	}
	return *account;
}

void ExtrasSettings::finishStreamerAccountInitialization() {
	auto &settings = getInstance();
	if (!settings._initialStreamerEnabled) {
		return;
	}
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (const auto session = account->maybeSession()) {
			(void)streamer(session);
		}
	}
	settings._initialStreamerEnabled.reset();
	save();
}

void ExtrasSettings::addShadowBan(int64 id) {
	if (_shadowBanIds.insert(id).second) {
		FiltersCacheController::rebuildCache();
		FiltersCacheController::fireUpdate();
		save();
	}
}

void ExtrasSettings::removeShadowBan(int64 id) {
	if (_shadowBanIds.erase(id) > 0) {
		FiltersCacheController::rebuildCache();
		FiltersCacheController::fireUpdate();
		save();
	}
}

void ExtrasSettings::validate() {
	ExtrasSettings defaults;
	auto modified = false;

	auto validateRange = [&](auto &var, auto min, auto max, const auto &defaultVar) {
		if (var.current() < min || var.current() > max) {
			var = defaultVar.current();
			modified = true;
		}
	};

	auto validateEnum = [&](auto &var, const auto &defaultVar, int max = 2) {
		auto intVal = static_cast<int>(var.current());
		if (intVal < 0 || intVal > max) {
			var = defaultVar.current();
			modified = true;
		}
	};

	validateEnum(_showPeerId, defaults._showPeerId);
	validateEnum(_channelBottomButton, defaults._channelBottomButton);
	validateEnum(_showReactionsPanelInContextMenu, defaults._showReactionsPanelInContextMenu);
	validateEnum(_showViewsPanelInContextMenu, defaults._showViewsPanelInContextMenu);
	validateEnum(_showUserMessagesInContextMenu, defaults._showUserMessagesInContextMenu);
	validateEnum(_showMessageDetailsInContextMenu, defaults._showMessageDetailsInContextMenu);
	validateEnum(_showRepeatMessageInContextMenu, defaults._showRepeatMessageInContextMenu);
	validateEnum(_showRepeatMessageNoQuoteInContextMenu, defaults._showRepeatMessageNoQuoteInContextMenu);
	validateEnum(_showAddFilterInContextMenu, defaults._showAddFilterInContextMenu);

	validateEnum(_translationProvider, defaults._translationProvider, 3);
	if ((_translationProvider.current() == TranslationProvider::Native)
		&& !Platform::IsTranslateProviderAvailable()) {
		_translationProvider = defaults._translationProvider.current();
		modified = true;
	}

	validateRange(
		_messageBubbleRadius,
		Ui::kBubbleRadiusSliderMin,
		Ui::kBubbleRadiusSliderMax,
		defaults._messageBubbleRadius);
	validateRange(_wideMultiplier, 0.5, 4.0, defaults._wideMultiplier);
	validateEnum(_messageLocateStyle, defaults._messageLocateStyle, 1);
	validateRange(_messageLocateDuration, 800, 4000, defaults._messageLocateDuration);
	validateRange(_messageLocateStroke, 1, 4, defaults._messageLocateStroke);
	validateRange(_messageLocateCorner, 12, 36, defaults._messageLocateCorner);
	validateRange(_messageLocatePinSize, 12, 32, defaults._messageLocatePinSize);
	validateRange(_messageLocateBounce, 0, 12, defaults._messageLocateBounce);
	if (!_messageLocateColor.current().isEmpty()
		&& !QColor(_messageLocateColor.current()).isValid()) {
		_messageLocateColor = QString();
		modified = true;
	}
	validateRange(_messageStickerScale, 0.5, 1.6, defaults._messageStickerScale);
	validateRange(_avatarCorners, 0, ExtrasUiSettings::kMaxAvatarCorners, defaults._avatarCorners);

	const auto embeddedType = _messageShotSettings._embeddedThemeType.current();
	if (embeddedType == 0) {
		// 旧白天主题改用简约白，截图已保存的强调色继续保留。
		_messageShotSettings._embeddedThemeType = 1;
		modified = true;
	}
	if (embeddedType < -1 || embeddedType > 2) {
		_messageShotSettings._embeddedThemeType = defaults._messageShotSettings._embeddedThemeType.current();
		_messageShotSettings._embeddedThemeAccentColor = defaults._messageShotSettings._embeddedThemeAccentColor.current();
		modified = true;
	}

	if (modified) {
		save();
	}
}

void ExtrasSettings::setSaveDeletedMessages(bool val) {
	if (_saveDeletedMessages.current() == val) return;
	_saveDeletedMessages = val;
	save();
}

void ExtrasSettings::setSaveMessagesHistory(bool val) {
	if (_saveMessagesHistory.current() == val) return;
	_saveMessagesHistory = val;
	save();
}

void ExtrasSettings::setSaveForBots(bool val) {
	if (_saveForBots.current() == val) return;
	_saveForBots = val;
	save();
}

void ExtrasSettings::setFiltersEnabled(bool val) {
	if (_filtersEnabled.current() == val) return;
	_filtersEnabled = val;
	save();
}

void ExtrasSettings::setFiltersEnabledInChats(bool val) {
	if (_filtersEnabledInChats.current() == val) return;
	_filtersEnabledInChats = val;
	save();
}

void ExtrasSettings::setHideFromBlocked(bool val) {
	if (_hideFromBlocked.current() == val) return;
	_hideFromBlocked = val;
	save();
}

void ExtrasSettings::setSemiTransparentDeletedMessages(bool val) {
	if (_semiTransparentDeletedMessages.current() == val) return;
	_semiTransparentDeletedMessages = val;
	save();
}

void ExtrasSettings::setDisableAds(bool val) {
	if (_disableAds.current() == val) return;
	_disableAds = val;
	save();
}

void ExtrasSettings::setDisableStories(bool val) {
	if (_disableStories.current() == val) return;
	_disableStories = val;
	save();
}

void ExtrasSettings::setHideGroupCalls(bool val) {
	if (_hideGroupCalls.current() == val) return;
	_hideGroupCalls = val;
	save();
}

void ExtrasSettings::setDisableChatBackground(bool val) {
	if (_disableChatBackground.current() == val) return;
	_disableChatBackground = val;
	save();
}

void ExtrasSettings::setShowBubbleOutline(bool val) {
	if (_showBubbleOutline.current() == val) return;
	_showBubbleOutline = val;
	save();
}

void ExtrasSettings::setDisableBubbleShadow(bool val) {
	if (_disableBubbleShadow.current() == val) {
		return;
	}
	_disableBubbleShadow = val;
	repaintApp();
	save();
}

void ExtrasSettings::setHidePremiumStatuses(bool val) {
	if (_hidePremiumStatuses.current() == val) return;
	_hidePremiumStatuses = val;
	save();
}

void ExtrasSettings::setHideProxySettingsIcon(bool val) {
	if (_hideProxySettingsIcon.current() == val) return;
	_hideProxySettingsIcon = val;
	save();
}

void ExtrasSettings::setShowDownloadsButtonInHeader(bool val) {
	if (_showDownloadsButtonInHeader.current() == val) return;
	_showDownloadsButtonInHeader = val;
	save();
}

void ExtrasSettings::setSkippedUpdateVersion(uint64 val) {
	if (_skippedUpdateVersion.current() == val) return;
	_skippedUpdateVersion = val;
	save();
}

void ExtrasSettings::setShowCommunityChannelInvite(bool val) {
	if (_showCommunityChannelInvite.current() == val) return;
	_showCommunityChannelInvite = val;
	save();
}

void ExtrasSettings::setShowOnlyAddedEmojisAndStickers(bool val) {
	if (_showOnlyAddedEmojisAndStickers.current() == val) return;
	_showOnlyAddedEmojisAndStickers = val;
	save();
}

void ExtrasSettings::setCollapseSimilarChannels(bool val) {
	if (_collapseSimilarChannels.current() == val) return;
	_collapseSimilarChannels = val;
	save();
}

void ExtrasSettings::setHideSimilarChannels(bool val) {
	if (_hideSimilarChannels.current() == val) return;
	_hideSimilarChannels = val;
	save();
}

void ExtrasSettings::setMessageBubbleRadius(int val) {
	if (_messageBubbleRadius.current() == val) return;
	_messageBubbleRadius = val;
	save();
}

void ExtrasSettings::setMessageLocateStyle(MessageLocateStyle val) {
	if (_messageLocateStyle.current() == val) return;
	_messageLocateStyle = val;
	save();
}

void ExtrasSettings::setMessageLocateColor(QString val) {
	if (_messageLocateColor.current() == val) return;
	_messageLocateColor = val;
	save();
}

void ExtrasSettings::setMessageLocateDuration(int val) {
	if (_messageLocateDuration.current() == val) return;
	_messageLocateDuration = val;
	save();
}

void ExtrasSettings::setMessageLocateStroke(int val) {
	if (_messageLocateStroke.current() == val) return;
	_messageLocateStroke = val;
	save();
}

void ExtrasSettings::setMessageLocateCorner(int val) {
	if (_messageLocateCorner.current() == val) return;
	_messageLocateCorner = val;
	save();
}

void ExtrasSettings::setMessageLocatePinSize(int val) {
	if (_messageLocatePinSize.current() == val) return;
	_messageLocatePinSize = val;
	save();
}

void ExtrasSettings::setMessageLocateBounce(int val) {
	if (_messageLocateBounce.current() == val) return;
	_messageLocateBounce = val;
	save();
}

void ExtrasSettings::setWideMultiplier(double val) {
	if (_wideMultiplier.current() == val) return;
	_wideMultiplier = val;
	// doesn't work because it should be set before style::StartManager()
	// ExtrasUiSettings::setWideMultiplier(val);
	// repaintApp();
	save();
}

void ExtrasSettings::setMessageStickerScale(double val) {
	if (_messageStickerScale.current() == val) return;
	_messageStickerScale = val;
	save();
}

void ExtrasSettings::setStickerTimestampOnHover(bool val) {
	if (_stickerTimestampOnHover.current() == val) return;
	_stickerTimestampOnHover = val;
	save();
}

void ExtrasSettings::setSpoofWebviewAsAndroid(bool val) {
	if (_spoofWebviewAsAndroid.current() == val) return;
	_spoofWebviewAsAndroid = val;
	save();
}

void ExtrasSettings::setDisableOpenLinkWarning(bool val) {
	if (_disableOpenLinkWarning.current() == val) return;
	_disableOpenLinkWarning = val;
	save();
}

void ExtrasSettings::setIncreaseWebviewHeight(bool val) {
	if (_increaseWebviewHeight.current() == val) return;
	_increaseWebviewHeight = val;
	save();
}

void ExtrasSettings::setIncreaseWebviewWidth(bool val) {
	if (_increaseWebviewWidth.current() == val) return;
	_increaseWebviewWidth = val;
	save();
}

void ExtrasSettings::setWindowMaterial(WindowMaterial val) {
	if (val < WindowMaterial::Off || val > WindowMaterial::Blur) {
		val = WindowMaterial::Off;
	}
	if (_windowMaterial.current() == val) {
		return;
	}
	_windowMaterial = val;
	save();
}

void ExtrasSettings::setIconPack(ExtrasUiSettings::IconPack value) {
	if (_iconPack.current() == value) {
		return;
	}
	_iconPack = value;
	save();
}

void ExtrasSettings::setNotificationStyle(NotificationStyle val) {
	if (val < NotificationStyle::Cards || val > NotificationStyle::Stack) {
		return;
	}
	if (_notificationStyle.current() == val) {
		return;
	}
	_notificationStyle = val;
	save();
}

void ExtrasSettings::setRemoveMessageTail(bool val) {
	if (_removeMessageTail.current() == val) return;
	_removeMessageTail = val;
	save();
}

void ExtrasSettings::setDisableNotificationsDelay(bool val) {
	if (_disableNotificationsDelay.current() == val) return;
	_disableNotificationsDelay = val;
	save();
}

void ExtrasSettings::setLocalPremium(bool val) {
	if (_localPremium.current() == val) return;
	_localPremium = val;
	save();
}

void ExtrasSettings::setDevFeaturesEnabled(bool val) {
	if (_devFeaturesExplicit && _devFeaturesEnabled.current() == val) return;
	_devFeaturesExplicit = true;
	_devFeaturesEnabled = val;
	save();
}

void ExtrasSettings::enableBadgeDevFeatures() {
	// 身份只决定默认值，用户手动关闭后不随名单刷新重新开启。
	if (_devFeaturesExplicit || _devFeaturesEnabled.current()) {
		return;
	}
	_devFeaturesEnabled = true;
	save();
}

void ExtrasSettings::setShowChannelReactions(bool val) {
	if (_showChannelReactions.current() == val) return;
	_showChannelReactions = val;
	save();
}

void ExtrasSettings::setShowGroupReactions(bool val) {
	if (_showGroupReactions.current() == val) return;
	_showGroupReactions = val;
	save();
}

void ExtrasSettings::setShowPrivateChatReactions(bool val) {
	if (_showPrivateChatReactions.current() == val) return;
	_showPrivateChatReactions = val;
	save();
}

QString ExtrasSettings::appDisplayName() const {
	const auto &name = _customAppName.current();
	return name.isEmpty() ? u"AstraGram"_q : name;
}

void ExtrasSettings::setCustomAppName(const QString &val) {
	const auto name = val.simplified();
	if (_customAppName.current() == name) {
		return;
	}
	_customAppName = name;
	save();
}

void ExtrasSettings::setCustomLogo(const QString &val) {
	if (_customLogo.current() == val) return;
	_customLogo = val;
	save();
}

void ExtrasSettings::setCustomLogoTint(bool val) {
	if (_customLogoTint.current() == val) return;
	_customLogoTint = val;
	save();
}

void ExtrasSettings::setSimpleQuotesAndReplies(bool val) {
	if (_simpleQuotesAndReplies.current() == val) return;
	_simpleQuotesAndReplies = val;
	save();
}

void ExtrasSettings::setHideFastShare(bool val) {
	if (_hideFastShare.current() == val) return;
	_hideFastShare = val;
	save();
}

void ExtrasSettings::setReplaceBottomInfoWithIcons(bool val) {
	if (_replaceBottomInfoWithIcons.current() == val) return;
	_replaceBottomInfoWithIcons = val;
	save();
}

void ExtrasSettings::setDeletedMark(const QString &val) {
	if (_deletedMark.current() == val) return;
	_deletedMark = val;
	save();
}

void ExtrasSettings::setEditedMark(const QString &val) {
	if (_editedMark.current() == val) return;
	_editedMark = val;
	save();
}

void ExtrasSettings::setUnlimitedRecentStickers(bool val) {
	if (_unlimitedRecentStickers.current() == val) return;
	_unlimitedRecentStickers = val;
	save();
}

void ExtrasSettings::setShowReactionsPanelInContextMenu(ContextMenuVisibility val) {
	if (_showReactionsPanelInContextMenu.current() == val) return;
	_showReactionsPanelInContextMenu = val;
	save();
}

void ExtrasSettings::setShowViewsPanelInContextMenu(ContextMenuVisibility val) {
	if (_showViewsPanelInContextMenu.current() == val) return;
	_showViewsPanelInContextMenu = val;
	save();
}

void ExtrasSettings::setShowUserMessagesInContextMenu(ContextMenuVisibility val) {
	if (_showUserMessagesInContextMenu.current() == val) return;
	_showUserMessagesInContextMenu = val;
	save();
}

void ExtrasSettings::setShowMessageDetailsInContextMenu(ContextMenuVisibility val) {
	if (_showMessageDetailsInContextMenu.current() == val) return;
	_showMessageDetailsInContextMenu = val;
	save();
}

void ExtrasSettings::setShowRepeatMessageInContextMenu(ContextMenuVisibility val) {
	if (_showRepeatMessageInContextMenu.current() == val) return;
	_showRepeatMessageInContextMenu = val;
	save();
}

void ExtrasSettings::setShowRepeatMessageNoQuoteInContextMenu(ContextMenuVisibility val) {
	if (_showRepeatMessageNoQuoteInContextMenu.current() == val) return;
	_showRepeatMessageNoQuoteInContextMenu = val;
	save();
}

void ExtrasSettings::setShowAddFilterInContextMenu(ContextMenuVisibility val) {
	if (_showAddFilterInContextMenu.current() == val) return;
	_showAddFilterInContextMenu = val;
	save();
}

void ExtrasSettings::setShowAttachButtonInMessageField(bool val) {
	if (_showAttachButtonInMessageField.current() == val) return;
	_showAttachButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowSendAsButtonInMessageField(bool val) {
	if (_showSendAsButtonInMessageField.current() == val) {
		return;
	}
	_showSendAsButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowEmojiButtonInMessageField(bool val) {
	if (_showEmojiButtonInMessageField.current() == val) return;
	_showEmojiButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowPhotoInAttachMenu(bool val) {
	if (_showPhotoInAttachMenu.current() == val) {
		return;
	}
	_showPhotoInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowFileInAttachMenu(bool val) {
	if (_showFileInAttachMenu.current() == val) {
		return;
	}
	_showFileInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowPollInAttachMenu(bool val) {
	if (_showPollInAttachMenu.current() == val) {
		return;
	}
	_showPollInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowTodoListInAttachMenu(bool val) {
	if (_showTodoListInAttachMenu.current() == val) {
		return;
	}
	_showTodoListInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowArticleInAttachMenu(bool val) {
	if (_showArticleInAttachMenu.current() == val) {
		return;
	}
	_showArticleInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowLocationInAttachMenu(bool val) {
	if (_showLocationInAttachMenu.current() == val) {
		return;
	}
	_showLocationInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowMusicInAttachMenu(bool val) {
	if (_showMusicInAttachMenu.current() == val) {
		return;
	}
	_showMusicInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowRecordMessageInAttachMenu(bool val) {
	if (_showRecordMessageInAttachMenu.current() == val) {
		return;
	}
	_showRecordMessageInAttachMenu = val;
	save();
}

void ExtrasSettings::setShowAutoDeleteButtonInMessageField(bool val) {
	if (_showAutoDeleteButtonInMessageField.current() == val) return;
	_showAutoDeleteButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowGiftButtonInMessageField(bool val) {
	if (_showGiftButtonInMessageField.current() == val) return;
	_showGiftButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowAiEditorButtonInMessageField(bool val) {
	if (_showAiEditorButtonInMessageField.current() == val) return;
	_showAiEditorButtonInMessageField = val;
	save();
}

void ExtrasSettings::setShowAttachPopup(bool val) {
	if (_showAttachPopup.current() == val) return;
	_showAttachPopup = val;
	save();
}

void ExtrasSettings::setShowEmojiPopup(bool val) {
	if (_showEmojiPopup.current() == val) return;
	_showEmojiPopup = val;
	save();
}

void ExtrasSettings::setShowMyProfileInDrawer(bool val) {
	if (_showMyProfileInDrawer.current() == val) return;
	_showMyProfileInDrawer = val;
	save();
}

void ExtrasSettings::setDrawerOrder(std::vector<QString> order) {
	order = normalizeDrawerOrder(std::move(order));
	if (_drawerOrder.current() == order) {
		return;
	}
	_drawerOrder = std::move(order);
	save();
}

void ExtrasSettings::setShowBotsInDrawer(bool val) {
	if (_showBotsInDrawer.current() == val) return;
	_showBotsInDrawer = val;
	save();
}

void ExtrasSettings::setShowNewGroupInDrawer(bool val) {
	if (_showNewGroupInDrawer.current() == val) return;
	_showNewGroupInDrawer = val;
	save();
}

void ExtrasSettings::setShowNewChannelInDrawer(bool val) {
	if (_showNewChannelInDrawer.current() == val) return;
	_showNewChannelInDrawer = val;
	save();
}

void ExtrasSettings::setShowContactsInDrawer(bool val) {
	if (_showContactsInDrawer.current() == val) return;
	_showContactsInDrawer = val;
	save();
}

void ExtrasSettings::setShowCallsInDrawer(bool val) {
	if (_showCallsInDrawer.current() == val) return;
	_showCallsInDrawer = val;
	save();
}

void ExtrasSettings::setShowSavedMessagesInDrawer(bool val) {
	if (_showSavedMessagesInDrawer.current() == val) return;
	_showSavedMessagesInDrawer = val;
	save();
}

void ExtrasSettings::setShowArchiveInDrawer(bool val) {
	if (_showArchiveInDrawer.current() == val) return;
	_showArchiveInDrawer = val;
	save();
}

void ExtrasSettings::setShowDonationDetailsInDrawer(bool val) {
	if (_showDonationDetailsInDrawer.current() == val) {
		return;
	}
	_showDonationDetailsInDrawer = val;
	save();
}

void ExtrasSettings::setShowNightModeToggleInDrawer(bool val) {
	if (_showNightModeToggleInDrawer.current() == val) return;
	_showNightModeToggleInDrawer = val;
	save();
}

void ExtrasSettings::setShowGhostToggleInDrawer(bool val) {
	if (_showGhostToggleInDrawer.current() == val) return;
	_showGhostToggleInDrawer = val;
	save();
}

void ExtrasSettings::setShowStreamerToggleInDrawer(bool val) {
	if (_showStreamerToggleInDrawer.current() == val) return;
	_showStreamerToggleInDrawer = val;
	save();
}

void ExtrasSettings::setShowGhostToggleInTray(bool val) {
	if (_showGhostToggleInTray.current() == val) return;
	_showGhostToggleInTray = val;
	save();
}

void ExtrasSettings::setShowStreamerToggleInTray(bool val) {
	if (_showStreamerToggleInTray.current() == val) return;
	_showStreamerToggleInTray = val;
	save();
}

void ExtrasSettings::setMonoFont(const QString &val) {
	if (_monoFont.current() == val) return;
	_monoFont = val;
	// doesn't work because `static const auto family = ...`
	// ExtrasUiSettings::setMonoFont(val);
	// repaintApp();
	save();
}

void ExtrasSettings::setHideNotificationCounters(bool val) {
	if (_hideNotificationCounters.current() == val) return;
	_hideNotificationCounters = val;
	save();
}

void ExtrasSettings::setHideNotificationBadge(bool val) {
	if (_hideNotificationBadge.current() == val) return;
	_hideNotificationBadge = val;
	Core::App().refreshApplicationIcon();
	Core::App().tray().updateIconCounters();
	Core::App().domain().notifyUnreadBadgeChanged();
	save();
}

void ExtrasSettings::setHideAllChatsFolder(bool val) {
	if (_hideAllChatsFolder.current() == val) return;
	_hideAllChatsFolder = val;
	save();
}

void ExtrasSettings::setChannelBottomButton(ChannelBottomButton val) {
	if (_channelBottomButton.current() == val) return;
	_channelBottomButton = val;
	save();
}

void ExtrasSettings::setQuickAdminShortcuts(bool val) {
	if (_quickAdminShortcuts.current() == val) return;
	_quickAdminShortcuts = val;
	save();
}

void ExtrasSettings::setDisableGreetingSticker(bool val) {
	if (_disableGreetingSticker.current() == val) return;
	_disableGreetingSticker = val;
	save();
}

void ExtrasSettings::setUseQuickForwardMenu(bool val) {
	if (_useQuickForwardMenu.current() == val) return;
	_useQuickForwardMenu = val;
	save();
}

void ExtrasSettings::setSendForwardFirst(bool val) {
	if (_sendForwardFirst.current() == val) return;
	_sendForwardFirst = val;
	save();
}

void ExtrasSettings::setMediaViewerInWindow(bool val) {
	if (_mediaViewerInWindow.current() == val) return;
	_mediaViewerInWindow = val;
	save();
}

void ExtrasSettings::setMediaViewerWheelZoom(bool val) {
	if (_mediaViewerWheelZoom == val) {
		return;
	}
	_mediaViewerWheelZoom = val;
	save();
}

void ExtrasSettings::setShowPeerId(PeerIdDisplay val) {
	if (_showPeerId.current() == val) return;
	_showPeerId = val;
	save();
}

void ExtrasSettings::setShowMessageSeconds(bool val) {
	if (_showMessageSeconds.current() == val) return;
	_showMessageSeconds = val;
	save();
}

void ExtrasSettings::setSmoothScrolling(bool val) {
	if (_smoothScrolling.current() == val) {
		return;
	}
	_smoothScrolling = val;
	save();
}

void ExtrasSettings::setShowMessageId(bool val) {
	if (_showMessageId.current() == val) return;
	_showMessageId = val;
	save();
}

void ExtrasSettings::setShowMessageShot(bool val) {
	if (_showMessageShot.current() == val) return;
	_showMessageShot = val;
	save();
}

void ExtrasSettings::setFilterZalgo(bool val) {
	if (_filterZalgo.current() == val) return;
	_filterZalgo = val;
	save();
}

void ExtrasSettings::setAutoSpaceSending(bool val) {
	if (_autoSpaceSending.current() == val) return;
	_autoSpaceSending = val;
	save();
}

void ExtrasSettings::setAutoSpaceEditing(bool val) {
	if (_autoSpaceEditing.current() == val) return;
	_autoSpaceEditing = val;
	save();
}

void ExtrasSettings::setAutoSpaceReceiving(bool val) {
	if (_autoSpaceReceiving.current() == val) return;
	_autoSpaceReceiving = val;
	save();
}

void ExtrasSettings::setStickerConfirmation(bool val) {
	if (_stickerConfirmation.current() == val) return;
	_stickerConfirmation = val;
	save();
}

void ExtrasSettings::setGifConfirmation(bool val) {
	if (_gifConfirmation.current() == val) return;
	_gifConfirmation = val;
	save();
}

void ExtrasSettings::setVoiceConfirmation(bool val) {
	if (_voiceConfirmation.current() == val) return;
	_voiceConfirmation = val;
	save();
}

void ExtrasSettings::setRoundConfirmation(bool val) {
	if (_roundConfirmation.current() == val) return;
	_roundConfirmation = val;
	save();
}

void ExtrasSettings::setTranslationProvider(TranslationProvider val) {
	if ((val == TranslationProvider::Native)
		&& !Platform::IsTranslateProviderAvailable()) {
		val = TranslationProvider::Telegram;
	}
	if (_translationProvider.current() == val) return;
	_translationProvider = val;
	if (const auto manager = Extras::Translator::TranslateManager::currentInstance()) {
		manager->resetCache();
	}
	save();
}

void ExtrasSettings::setAdaptiveCoverColor(bool val) {
	if (_adaptiveCoverColor.current() == val) return;
	_adaptiveCoverColor = val;
	save();
}

void ExtrasSettings::setImproveLinkPreviews(bool val) {
	if (_improveLinkPreviews.current() == val) return;
	_improveLinkPreviews = val;
	save();
}


void ExtrasSettings::setAvatarCorners(int val) {
	if (_avatarCorners.current() == val) return;
	_avatarCorners = val;
	ExtrasUiSettings::setAvatarCorners(val);
	save();
}

void ExtrasSettings::setSingleCornerRadius(bool val) {
	if (_singleCornerRadius.current() == val) return;
	_singleCornerRadius = val;
	repaintApp();
	save();
}

void StreamerModeAccountSettings::setEnabled(bool enabled) {
	if (_enabled.current() == enabled) {
		return;
	}
	_enabled = enabled;
	ExtrasSettings::save();
}

void to_json(nlohmann::json &j, const StreamerModeAccountSettings &s) {
	j = json{ { "enabled", s._enabled.current() } };
}

void from_json(const nlohmann::json &j, StreamerModeAccountSettings &s) {
	s._enabled = j.value("enabled", false);
}

void to_json(nlohmann::json &j, const ExtrasSettings &s) {
	auto ghostAccounts = nlohmann::json::object();
	for (const auto &[key, value] : s._ghostAccounts) {
		ghostAccounts[std::to_string(key)] = *value;
	}
	if (s._initialGhostSettings) {
		ghostAccounts["0"] = *s._initialGhostSettings;
	}
	auto streamerAccounts = json::object();
	for (const auto &[id, account] : s._streamerAccounts) {
		streamerAccounts[std::to_string(id)] = *account;
	}

	j = nlohmann::json{
		{"ghostModeSettings", ghostAccounts},
		{"saveDeletedMessages", s._saveDeletedMessages.current()},
		{"saveMessagesHistory", s._saveMessagesHistory.current()},
		{"saveForBots", s._saveForBots.current()},
		{"shadowBanIds", s._shadowBanIds},
		{"filtersEnabled", s._filtersEnabled.current()},
		{"filtersEnabledInChats", s._filtersEnabledInChats.current()},
		{"hideFromBlocked", s._hideFromBlocked.current()},
		{"semiTransparentDeletedMessages", s._semiTransparentDeletedMessages.current()},
		{"disableAds", s._disableAds.current()},
		{"disableStories", s._disableStories.current()},
		{"hideGroupCalls", s._hideGroupCalls.current()},
		{"disableChatBackground", s._disableChatBackground.current()},
		{"showBubbleOutline", s._showBubbleOutline.current()},
		{"disableBubbleShadow", s._disableBubbleShadow.current()},
		{"hidePremiumStatuses", s._hidePremiumStatuses.current()},
		{"hideProxySettingsIcon", s._hideProxySettingsIcon.current()},
		{"showDownloadsButtonInHeader", s._showDownloadsButtonInHeader.current()},
		{"skippedUpdateVersion", s._skippedUpdateVersion.current()},
		{"showCommunityChannelInvite", s._showCommunityChannelInvite.current()},
		{"showOnlyAddedEmojisAndStickers", s._showOnlyAddedEmojisAndStickers.current()},
		{"collapseSimilarChannels", s._collapseSimilarChannels.current()},
		{"hideSimilarChannels", s._hideSimilarChannels.current()},
		{"messageBubbleRadius", s._messageBubbleRadius.current()},
		{"messageLocateStyle", static_cast<int>(s._messageLocateStyle.current())},
		{"messageLocateColor", s._messageLocateColor.current()},
		{"messageLocateDuration", s._messageLocateDuration.current()},
		{"messageLocateStroke", s._messageLocateStroke.current()},
		{"messageLocateCorner", s._messageLocateCorner.current()},
		{"messageLocatePinSize", s._messageLocatePinSize.current()},
		{"messageLocateBounce", s._messageLocateBounce.current()},
		{"disableOpenLinkWarning", s._disableOpenLinkWarning.current()},
		{"wideMultiplier", s._wideMultiplier.current()},
		{"messageStickerScale", s._messageStickerScale.current()},
		{"stickerTimestampOnHover", s._stickerTimestampOnHover.current()},
		{"spoofWebviewAsAndroid", s._spoofWebviewAsAndroid.current()},
		{"increaseWebviewHeight", s._increaseWebviewHeight.current()},
		{"increaseWebviewWidth", s._increaseWebviewWidth.current()},
		{"windowMaterial", static_cast<int>(s._windowMaterial.current())},
		{"iconPack", static_cast<int>(s._iconPack.current())},
		{"notificationStyle", static_cast<int>(s._notificationStyle.current())},
		{"removeMessageTail", s._removeMessageTail.current()},
		{"disableNotificationsDelay", s._disableNotificationsDelay.current()},
		{"localPremium", s._localPremium.current()},
		{"devFeaturesEnabled", s._devFeaturesEnabled.current()},
		{"devFeaturesExplicit", s._devFeaturesExplicit},
		{"showChannelReactions", s._showChannelReactions.current()},
		{"showGroupReactions", s._showGroupReactions.current()},
		{"showPrivateChatReactions", s._showPrivateChatReactions.current()},
		{"customAppName", s._customAppName.current()},
		{"customLogo", s._customLogo.current()},
		{"customLogoTint", s._customLogoTint.current()},
		{"simpleQuotesAndReplies", s._simpleQuotesAndReplies.current()},
		{"hideFastShare", s._hideFastShare.current()},
		{"replaceBottomInfoWithIcons", s._replaceBottomInfoWithIcons.current()},
		{"deletedMark", s._deletedMark.current()},
		{"editedMark", s._editedMark.current()},
		{"unlimitedRecentStickers", s._unlimitedRecentStickers.current()},
		{"showReactionsPanelInContextMenu", s._showReactionsPanelInContextMenu.current()},
		{"showViewsPanelInContextMenu", s._showViewsPanelInContextMenu.current()},
		{"showUserMessagesInContextMenu", s._showUserMessagesInContextMenu.current()},
		{"showMessageDetailsInContextMenu", s._showMessageDetailsInContextMenu.current()},
		{"showRepeatMessageInContextMenu", s._showRepeatMessageInContextMenu.current()},
		{"showRepeatMessageNoQuoteInContextMenu", s._showRepeatMessageNoQuoteInContextMenu.current()},
		{"showAddFilterInContextMenu", s._showAddFilterInContextMenu.current()},
		{"showAttachButtonInMessageField", s._showAttachButtonInMessageField.current()},
		{"showSendAsButtonInMessageField", s._showSendAsButtonInMessageField.current()},
		{"showEmojiButtonInMessageField", s._showEmojiButtonInMessageField.current()},
		{"showPhotoInAttachMenu", s._showPhotoInAttachMenu.current()},
		{"showFileInAttachMenu", s._showFileInAttachMenu.current()},
		{"showPollInAttachMenu", s._showPollInAttachMenu.current()},
		{"showTodoListInAttachMenu", s._showTodoListInAttachMenu.current()},
		{"showArticleInAttachMenu", s._showArticleInAttachMenu.current()},
		{"showLocationInAttachMenu", s._showLocationInAttachMenu.current()},
		{"showMusicInAttachMenu", s._showMusicInAttachMenu.current()},
		{"showRecordMessageInAttachMenu", s._showRecordMessageInAttachMenu.current()},
		{"showAutoDeleteButtonInMessageField", s._showAutoDeleteButtonInMessageField.current()},
		{"showGiftButtonInMessageField", s._showGiftButtonInMessageField.current()},
		{"showAiEditorButtonInMessageField", s._showAiEditorButtonInMessageField.current()},
		{"showAttachPopup", s._showAttachPopup.current()},
		{"showEmojiPopup", s._showEmojiPopup.current()},
		{"showMyProfileInDrawer", s._showMyProfileInDrawer.current()},
		{"drawerOrder", s._drawerOrder.current()},
		{"showBotsInDrawer", s._showBotsInDrawer.current()},
		{"showNewGroupInDrawer", s._showNewGroupInDrawer.current()},
		{"showNewChannelInDrawer", s._showNewChannelInDrawer.current()},
		{"showContactsInDrawer", s._showContactsInDrawer.current()},
		{"showCallsInDrawer", s._showCallsInDrawer.current()},
		{"showSavedMessagesInDrawer", s._showSavedMessagesInDrawer.current()},
		{"showArchiveInDrawer", s._showArchiveInDrawer.current()},
		{"showDonationDetailsInDrawer", s._showDonationDetailsInDrawer.current()},
		{"showNightModeToggleInDrawer", s._showNightModeToggleInDrawer.current()},
		{"showGhostToggleInDrawer", s._showGhostToggleInDrawer.current()},
		{"showStreamerToggleInDrawer", s._showStreamerToggleInDrawer.current()},
		{"showGhostToggleInTray", s._showGhostToggleInTray.current()},
		{"showStreamerToggleInTray", s._showStreamerToggleInTray.current()},
		{"monoFont", s._monoFont.current()},
		{"hideNotificationCounters", s._hideNotificationCounters.current()},
		{"hideNotificationBadge", s._hideNotificationBadge.current()},
		{"hideAllChatsFolder", s._hideAllChatsFolder.current()},
		{"channelBottomButton", s._channelBottomButton.current()},
		{"quickAdminShortcuts", s._quickAdminShortcuts.current()},
		{"disableGreetingSticker", s._disableGreetingSticker.current()},
		{"useQuickForwardMenu", s._useQuickForwardMenu.current()},
		{"sendForwardFirst", s._sendForwardFirst.current()},
		{"mediaViewerInWindow", s._mediaViewerInWindow.current()},
		{"mediaViewerWheelZoom", s._mediaViewerWheelZoom},
		{"showPeerId", s._showPeerId.current()},
		{"showMessageSeconds", s._showMessageSeconds.current()},
		{"smoothScrolling", s._smoothScrolling.current()},
		{"showMessageId", s._showMessageId.current()},
		{"showMessageShot", s._showMessageShot.current()},
		{"filterZalgo", s._filterZalgo.current()},
		{"autoSpaceSending", s._autoSpaceSending.current()},
		{"autoSpaceEditing", s._autoSpaceEditing.current()},
		{"autoSpaceReceiving", s._autoSpaceReceiving.current()},
		{"stickerConfirmation", s._stickerConfirmation.current()},
		{"gifConfirmation", s._gifConfirmation.current()},
		{"voiceConfirmation", s._voiceConfirmation.current()},
		{"roundConfirmation", s._roundConfirmation.current()},
		{"translationProvider", s._translationProvider.current()},
		{"adaptiveCoverColor", s._adaptiveCoverColor.current()},
		{"improveLinkPreviews", s._improveLinkPreviews.current()},
		{"avatarCorners", s._avatarCorners.current()},
		{"singleCornerRadius", s._singleCornerRadius.current()},
		{"streamerModeSettings", streamerAccounts},
		{"messageShotSettings", s._messageShotSettings}
	};
	if (s._initialGhostSettings) {
		j["useGlobalGhostMode"] = true;
	}
	if (s._initialStreamerEnabled) {
		j["streamerMode"] = *s._initialStreamerEnabled;
	}
}

void from_json(const nlohmann::json &j, ExtrasSettings &s) {
	ExtrasSettings defaults;

	if (const auto accounts = j.find("ghostModeSettings");
		accounts != j.end() && accounts->is_object()) {
		const auto global = accounts->find("0");
		if (j.value("useGlobalGhostMode", true) && global != accounts->end()) {
			// 启动恢复完已有账号后保存一次，后续新账号使用自己的默认值。
			s._initialGhostSettings = *global;
			for (const auto &[id, account] : s._ghostAccounts) {
				global->get_to(*account);
			}
		}
		for (const auto &[key, value] : accounts->items()) {
			const auto id = QString::fromStdString(key).toULongLong();
			if (!id || s._initialGhostSettings) {
				continue;
			}
			auto &account = s._ghostAccounts[id];
			if (!account) {
				account = std::make_unique<GhostModeAccountSettings>(id);
			}
			value.get_to(*account);
		}
	}
	s._saveDeletedMessages = j.value("saveDeletedMessages", defaults._saveDeletedMessages.current());
	s._saveMessagesHistory = j.value("saveMessagesHistory", defaults._saveMessagesHistory.current());
	s._saveForBots = j.value("saveForBots", defaults._saveForBots.current());
	s._shadowBanIds = j.value("shadowBanIds", defaults._shadowBanIds);
	s._filtersEnabled = j.value("filtersEnabled", defaults._filtersEnabled.current());
	s._filtersEnabledInChats = j.value("filtersEnabledInChats", defaults._filtersEnabledInChats.current());
	s._hideFromBlocked = j.value("hideFromBlocked", defaults._hideFromBlocked.current());
	s._semiTransparentDeletedMessages = j.value("semiTransparentDeletedMessages", defaults._semiTransparentDeletedMessages.current());
	s._disableAds = j.value("disableAds", defaults._disableAds.current());
	s._disableStories = j.value("disableStories", defaults._disableStories.current());
	s._hideGroupCalls = j.value("hideGroupCalls", defaults._hideGroupCalls.current());
	s._disableChatBackground = j.value("disableChatBackground", defaults._disableChatBackground.current());
	s._showBubbleOutline = j.value("showBubbleOutline", defaults._showBubbleOutline.current());
	s._disableBubbleShadow = j.value("disableBubbleShadow", defaults._disableBubbleShadow.current());
	s._hidePremiumStatuses = j.value("hidePremiumStatuses", defaults._hidePremiumStatuses.current());
	s._hideProxySettingsIcon = j.value("hideProxySettingsIcon", defaults._hideProxySettingsIcon.current());
	s._showDownloadsButtonInHeader = j.contains("showDownloadsButtonInHeader")
		? j.value("showDownloadsButtonInHeader", defaults._showDownloadsButtonInHeader.current())
		: j.value("showDownloadsButtonInSearch", defaults._showDownloadsButtonInHeader.current());
	s._skippedUpdateVersion = j.value("skippedUpdateVersion", defaults._skippedUpdateVersion.current());
	s._showCommunityChannelInvite = j.value("showCommunityChannelInvite", defaults._showCommunityChannelInvite.current());
	s._showOnlyAddedEmojisAndStickers = j.value("showOnlyAddedEmojisAndStickers", defaults._showOnlyAddedEmojisAndStickers.current());
	s._collapseSimilarChannels = j.value("collapseSimilarChannels", defaults._collapseSimilarChannels.current());
	s._hideSimilarChannels = j.value("hideSimilarChannels", defaults._hideSimilarChannels.current());
	s._messageBubbleRadius = j.value("messageBubbleRadius", defaults._messageBubbleRadius.current());
	s._messageLocateStyle = static_cast<MessageLocateStyle>(j.value("messageLocateStyle", 0));
	s._messageLocateColor = j.value("messageLocateColor", defaults._messageLocateColor.current());
	s._messageLocateDuration = j.value("messageLocateDuration", defaults._messageLocateDuration.current());
	s._messageLocateStroke = j.value("messageLocateStroke", defaults._messageLocateStroke.current());
	s._messageLocateCorner = j.value("messageLocateCorner", defaults._messageLocateCorner.current());
	s._messageLocatePinSize = j.value("messageLocatePinSize", defaults._messageLocatePinSize.current());
	s._messageLocateBounce = j.value("messageLocateBounce", defaults._messageLocateBounce.current());
	s._disableOpenLinkWarning = j.value("disableOpenLinkWarning", defaults._disableOpenLinkWarning.current());
	s._wideMultiplier = j.value("wideMultiplier", defaults._wideMultiplier.current());
	s._messageStickerScale = j.value("messageStickerScale", defaults._messageStickerScale.current());
	s._stickerTimestampOnHover = j.value("stickerTimestampOnHover", defaults._stickerTimestampOnHover.current());
	s._spoofWebviewAsAndroid = j.value("spoofWebviewAsAndroid", defaults._spoofWebviewAsAndroid.current());
	s._increaseWebviewHeight = j.value("increaseWebviewHeight", defaults._increaseWebviewHeight.current());
	s._increaseWebviewWidth = j.value("increaseWebviewWidth", defaults._increaseWebviewWidth.current());
	const auto material = j.find("windowMaterial");
	const auto notificationStyle = j.find("notificationStyle");
	s._notificationStyle = (notificationStyle != j.end()
		&& notificationStyle->is_number_integer()
		&& *notificationStyle >= 0
		&& *notificationStyle <= static_cast<int>(NotificationStyle::Stack))
		? static_cast<NotificationStyle>(notificationStyle->get<int>())
		: NotificationStyle::Cards;
	s._windowMaterial = (material != j.end()
		&& material->is_number_integer()
		&& *material >= 0
		&& *material <= static_cast<int>(WindowMaterial::Blur))
		? static_cast<WindowMaterial>(material->get<int>())
		: WindowMaterial::Off;
	using IconPack = ExtrasUiSettings::IconPack;
	const auto iconPack = j.find("iconPack");
	s._iconPack = (iconPack != j.end()
		&& iconPack->is_number_integer()
		&& *iconPack >= static_cast<int>(IconPack::Default)
		&& *iconPack <= static_cast<int>(IconPack::Remix))
		? static_cast<IconPack>(iconPack->get<int>())
		: IconPack::Default;
	s._removeMessageTail = j.value("removeMessageTail", defaults._removeMessageTail.current());
	s._disableNotificationsDelay = j.value("disableNotificationsDelay", defaults._disableNotificationsDelay.current());
	s._localPremium = j.value("localPremium", defaults._localPremium.current());
	s._devFeaturesEnabled = j.value("devFeaturesEnabled", defaults._devFeaturesEnabled.current());
	s._devFeaturesExplicit = j.value("devFeaturesExplicit", j.contains("devFeaturesEnabled"));
	s._showChannelReactions = j.value("showChannelReactions", defaults._showChannelReactions.current());
	s._showGroupReactions = j.value("showGroupReactions", defaults._showGroupReactions.current());
	s._showPrivateChatReactions = j.value("showPrivateChatReactions", defaults._showPrivateChatReactions.current());
	s._customAppName = j.value("customAppName", defaults._customAppName.current()).simplified();
	const auto customLogo = j.value("customLogo", defaults._customLogo.current());
	s._customLogo = ExtrasFeatures::CustomLogo::isStoredName(customLogo)
		? customLogo
		: QString();
	s._customLogoTint = j.value("customLogoTint", defaults._customLogoTint.current());
	s._simpleQuotesAndReplies = j.value("simpleQuotesAndReplies", defaults._simpleQuotesAndReplies.current());
	s._hideFastShare = j.value("hideFastShare", defaults._hideFastShare.current());
	s._replaceBottomInfoWithIcons = j.value("replaceBottomInfoWithIcons", defaults._replaceBottomInfoWithIcons.current());
	s._deletedMark = j.value("deletedMark", defaults._deletedMark.current());
	s._editedMark = j.value("editedMark", defaults._editedMark.current());
	s._unlimitedRecentStickers = j.value("unlimitedRecentStickers", defaults._unlimitedRecentStickers.current());
	s._showReactionsPanelInContextMenu = j.value("showReactionsPanelInContextMenu", defaults._showReactionsPanelInContextMenu.current());
	s._showViewsPanelInContextMenu = j.value("showViewsPanelInContextMenu", defaults._showViewsPanelInContextMenu.current());
	s._showUserMessagesInContextMenu = j.value("showUserMessagesInContextMenu", defaults._showUserMessagesInContextMenu.current());
	s._showMessageDetailsInContextMenu = j.value("showMessageDetailsInContextMenu", defaults._showMessageDetailsInContextMenu.current());
	s._showRepeatMessageInContextMenu = j.value("showRepeatMessageInContextMenu", defaults._showRepeatMessageInContextMenu.current());
	s._showRepeatMessageNoQuoteInContextMenu = j.value("showRepeatMessageNoQuoteInContextMenu", defaults._showRepeatMessageNoQuoteInContextMenu.current());
	s._showAddFilterInContextMenu = j.value("showAddFilterInContextMenu", defaults._showAddFilterInContextMenu.current());
	s._showAttachButtonInMessageField = j.value("showAttachButtonInMessageField", defaults._showAttachButtonInMessageField.current());
	s._showSendAsButtonInMessageField = j.value("showSendAsButtonInMessageField", defaults._showSendAsButtonInMessageField.current());
	s._showEmojiButtonInMessageField = j.value("showEmojiButtonInMessageField", defaults._showEmojiButtonInMessageField.current());
	s._showPhotoInAttachMenu = j.value("showPhotoInAttachMenu", defaults._showPhotoInAttachMenu.current());
	s._showFileInAttachMenu = j.value("showFileInAttachMenu", defaults._showFileInAttachMenu.current());
	s._showPollInAttachMenu = j.value("showPollInAttachMenu", defaults._showPollInAttachMenu.current());
	s._showTodoListInAttachMenu = j.value("showTodoListInAttachMenu", defaults._showTodoListInAttachMenu.current());
	s._showArticleInAttachMenu = j.value("showArticleInAttachMenu", defaults._showArticleInAttachMenu.current());
	s._showLocationInAttachMenu = j.value("showLocationInAttachMenu", defaults._showLocationInAttachMenu.current());
	s._showMusicInAttachMenu = j.value("showMusicInAttachMenu", defaults._showMusicInAttachMenu.current());
	s._showRecordMessageInAttachMenu = j.contains("showRecordMessageInAttachMenu")
		? j.value("showRecordMessageInAttachMenu", defaults._showRecordMessageInAttachMenu.current())
		: j.value("showMicrophoneButtonInMessageField", defaults._showRecordMessageInAttachMenu.current());
	s._showAutoDeleteButtonInMessageField = j.value("showAutoDeleteButtonInMessageField", defaults._showAutoDeleteButtonInMessageField.current());
	s._showGiftButtonInMessageField = j.value("showGiftButtonInMessageField", defaults._showGiftButtonInMessageField.current());
	s._showAiEditorButtonInMessageField = j.value("showAiEditorButtonInMessageField", defaults._showAiEditorButtonInMessageField.current());
	s._showAttachPopup = j.value("showAttachPopup", defaults._showAttachPopup.current());
	s._showEmojiPopup = j.value("showEmojiPopup", defaults._showEmojiPopup.current());
	s._showMyProfileInDrawer = j.value("showMyProfileInDrawer", defaults._showMyProfileInDrawer.current());
	s._drawerOrder = normalizeDrawerOrder(j.value("drawerOrder", std::vector<QString>()));
	s._showBotsInDrawer = j.value("showBotsInDrawer", defaults._showBotsInDrawer.current());
	s._showNewGroupInDrawer = j.value("showNewGroupInDrawer", defaults._showNewGroupInDrawer.current());
	s._showNewChannelInDrawer = j.value("showNewChannelInDrawer", defaults._showNewChannelInDrawer.current());
	s._showContactsInDrawer = j.value("showContactsInDrawer", defaults._showContactsInDrawer.current());
	s._showCallsInDrawer = j.value("showCallsInDrawer", defaults._showCallsInDrawer.current());
	s._showSavedMessagesInDrawer = j.value("showSavedMessagesInDrawer", defaults._showSavedMessagesInDrawer.current());
	s._showArchiveInDrawer = j.value("showArchiveInDrawer", defaults._showArchiveInDrawer.current());
	s._showDonationDetailsInDrawer = j.value("showDonationDetailsInDrawer", defaults._showDonationDetailsInDrawer.current());
	s._showNightModeToggleInDrawer = j.value("showNightModeToggleInDrawer", defaults._showNightModeToggleInDrawer.current());
	s._showGhostToggleInDrawer = j.value("showGhostToggleInDrawer", defaults._showGhostToggleInDrawer.current());
	s._showStreamerToggleInDrawer = j.value("showStreamerToggleInDrawer", defaults._showStreamerToggleInDrawer.current());
	s._showGhostToggleInTray = j.value("showGhostToggleInTray", defaults._showGhostToggleInTray.current());
	s._showStreamerToggleInTray = j.value("showStreamerToggleInTray", defaults._showStreamerToggleInTray.current());
	s._monoFont = j.value("monoFont", defaults._monoFont.current());
	s._hideNotificationCounters = j.value("hideNotificationCounters", defaults._hideNotificationCounters.current());
	s._hideNotificationBadge = j.value("hideNotificationBadge", defaults._hideNotificationBadge.current());
	s._hideAllChatsFolder = j.value("hideAllChatsFolder", defaults._hideAllChatsFolder.current());
	s._channelBottomButton = j.value("channelBottomButton", defaults._channelBottomButton.current());
	s._quickAdminShortcuts = j.value("quickAdminShortcuts", defaults._quickAdminShortcuts.current());
	s._disableGreetingSticker = j.value("disableGreetingSticker", defaults._disableGreetingSticker.current());
	s._useQuickForwardMenu = j.value("useQuickForwardMenu", defaults._useQuickForwardMenu.current());
	s._sendForwardFirst = j.value("sendForwardFirst", defaults._sendForwardFirst.current());
	s._mediaViewerInWindow = j.value("mediaViewerInWindow", defaults._mediaViewerInWindow.current());
	s._mediaViewerWheelZoom = j.value("mediaViewerWheelZoom", defaults._mediaViewerWheelZoom);
	s._showPeerId = j.value("showPeerId", defaults._showPeerId.current());
	s._showMessageSeconds = j.value("showMessageSeconds", defaults._showMessageSeconds.current());
	s._smoothScrolling = j.value("smoothScrolling", defaults._smoothScrolling.current());
	s._showMessageId = j.value("showMessageId", defaults._showMessageId.current());
	s._showMessageShot = j.value("showMessageShot", defaults._showMessageShot.current());
	s._filterZalgo = j.value("filterZalgo", defaults._filterZalgo.current());
	s._autoSpaceSending = j.value("autoSpaceSending", defaults._autoSpaceSending.current());
	s._autoSpaceEditing = j.value("autoSpaceEditing", defaults._autoSpaceEditing.current());
	s._autoSpaceReceiving = j.value("autoSpaceReceiving", defaults._autoSpaceReceiving.current());
	s._stickerConfirmation = j.value("stickerConfirmation", defaults._stickerConfirmation.current());
	s._gifConfirmation = j.value("gifConfirmation", defaults._gifConfirmation.current());
	s._voiceConfirmation = j.value("voiceConfirmation", defaults._voiceConfirmation.current());
	s._roundConfirmation = j.value("roundConfirmation", defaults._roundConfirmation.current());
	s._translationProvider = j.value("translationProvider", defaults._translationProvider.current());
	s._adaptiveCoverColor = j.value("adaptiveCoverColor", defaults._adaptiveCoverColor.current());
	s._improveLinkPreviews = j.value("improveLinkPreviews", defaults._improveLinkPreviews.current());
	s._avatarCorners = j.value("avatarCorners", defaults._avatarCorners.current());
	s._singleCornerRadius = j.value("singleCornerRadius", defaults._singleCornerRadius.current());
	if (const auto accounts = j.find("streamerModeSettings");
		accounts != j.end() && accounts->is_object()) {
		for (const auto &[key, value] : accounts->items()) {
			const auto id = QString::fromStdString(key).toULongLong();
			if (!id) {
				continue;
			}
			auto &account = s._streamerAccounts[id];
			if (!account) {
				account = std::make_unique<StreamerModeAccountSettings>();
			}
			value.get_to(*account);
		}
	}
	if (j.contains("streamerMode")) {
		s._initialStreamerEnabled = j.at("streamerMode").get<bool>();
		for (const auto &[id, account] : s._streamerAccounts) {
			from_json(json{ { "enabled", *s._initialStreamerEnabled } }, *account);
		}
	}

	if (j.contains("messageShotSettings") && j["messageShotSettings"].is_object()) {
		j["messageShotSettings"].get_to(s._messageShotSettings);
	}
}
