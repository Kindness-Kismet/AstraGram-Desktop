#include "extras/ui/context_menu/context_menu.h"

#include "apiwrap.h"
#include "lang_auto.h"
#include "mainwidget.h"
#include "api/api_sending.h"
#include "extras/extras_settings.h"
#include "extras/data/messages_storage.h"
#include "extras/features/delete_messages/delete_own_messages.h"
#include "extras/features/delete_messages/local_message_deletion.h"
#include "extras/features/filters/filters_controller.h"
#include "extras/features/forward/extras_forward.h"
#include "extras/features/forward/extras_forward_rich.h"
#include "extras/features/video_cover/video_cover.h"
#include "extras/ui/context_menu/menu_item_subtext.h"
#include "extras/ui/message_history/history_section.h"
#include "extras/ui/settings/filters/edit_filter.h"
#include "extras/ui/settings/filters/settings_filters_list.h"
#include "extras/utils/telegram_helpers.h"
#include "base/call_delayed.h"
#include "base/random.h"
#include "base/qt/qt_key_modifiers.h"
#include "base/unixtime.h"
#include "core/mime_type.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_participant_status.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_search_controller.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item_components.h"
#include "history/view/history_view_context_menu.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"
#include "main/session/send_as_peers.h"
#include "styles/style_extras_icons.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "ui/boxes/confirm_box.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

namespace ExtrasUi {

namespace {

Fn<void()> ClearDeletedMessagesHandler(not_null<Window::SessionController*> controller, not_null<PeerData*> peer, ID topicId) {
	return [=] {
		controller->show(Ui::MakeConfirmBox({
			.text = tr::extras_ClearDeletedMessagesText(tr::now),
			.confirmed = [=](Fn<void()> &&close) {
				auto items = std::vector<not_null<HistoryItem*>>();
				for (const auto &block : peer->owner().history(peer)->blocks) {
					for (const auto &view : block->messages) {
						const auto item = view->data();
						if (!item->isDeleted()) {
							continue;
						}
						if (topicId && item->topicRootId().bare != topicId) {
							continue;
						}
						items.push_back(item);
					}
				}
				ExtrasMessages::clearDeletedMessages(peer, topicId);
				for (const auto item : items) {
					item->destroy();
				}
				close();
			},
			.confirmText = tr::extras_ClearDeletedMessagesActionText(tr::now),
			.cancelText = tr::lng_cancel(),
			.confirmStyle = &st::attentionBoxButton,
		}));
	};
}

void DeleteMyMessagesAfterConfirm(not_null<PeerData*> peer) {
	const auto session = &peer->session();

	if (const auto channel = peer->asChannel()) {
		if (channel->isMegagroup() && channel->canDeleteMessages()) {
			session->api().deleteAllFromParticipant(channel, session->user());
			return;
		}
	}

	auto collected = std::make_shared<std::vector<MsgId>>();

	const auto removeNext = std::make_shared<Fn<void(int)>>();
	const auto requestNext = std::make_shared<Fn<void(MsgId)>>();
	const auto weakRemove = std::weak_ptr(removeNext);
	const auto weakRequest = std::weak_ptr(requestNext);

	*removeNext = crl::guard(session, [=](int index)
	{
		if (index >= int(collected->size())) {
			DEBUG_LOG(("Deleted all %1 my messages in this chat").arg(collected->size()));
			return;
		}
		const auto next = weakRemove.lock();
		Expects(next != nullptr);

		QVector<MTPint> ids;
		ids.reserve(std::min<int>(100, collected->size() - index));
		for (auto i = 0; i < 100 && (index + i) < int(collected->size()); ++i) {
			ids.push_back(MTP_int((*collected)[index + i].bare));
		}

		const auto batch = index / 100 + 1;
		const auto done = [=](
				const MTPmessages_AffectedMessages &result,
				Fn<void()> finish)
		{
			Extras::DeleteMessages::forgetLocalMessages(session, peer->id, ids, [=] {
				session->api().applyAffectedMessages(peer, result);
				finish();
				const auto deleted = index + ids.size();
				DEBUG_LOG(("Deleted batch %1, total deleted %2/%3").arg(batch).arg(deleted).arg(collected->size()));
				const auto delay = crl::time(500 + base::RandomValue<int>() % 500);
				base::call_delayed(delay, session, [=] { (*next)(deleted); });
			});
		};
		const auto fail = [=](const MTP::Error &error, Fn<void()> finish)
		{
			finish();
			const auto type = error.type();
			DEBUG_LOG(("Delete batch %1 failed: %2").arg(batch).arg(type));

			if (type.startsWith(u"FLOOD_WAIT_"_q)
				|| type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)) {
				const auto underscore = type.lastIndexOf('_');
				const auto seconds = (underscore >= 0)
					? type.mid(underscore + 1).toInt()
					: 0;
				const auto delay = crl::time(std::max(seconds, 1) * 1000);
				base::call_delayed(delay, session, [=] { (*next)(index); });
				return;
			}

			if (type == u"MESSAGE_DELETE_FORBIDDEN"_q
				|| type == u"MSG_ID_INVALID"_q
				|| type == u"MESSAGE_ID_INVALID"_q) {
				DEBUG_LOG(("Skipping batch %1 (%2 ids)").arg(batch).arg(ids.size()));
				const auto delay = crl::time(500 + base::RandomValue<int>() % 500);
				base::call_delayed(delay, session, [=] { (*next)(index + ids.size()); });
				return;
			}

			DEBUG_LOG(("Stopping deletion, unrecoverable error: %1").arg(type));
		};

		Extras::DeleteMessages::forgetLocalMessages(session, peer->id, ids, [=] {
			const auto history = session->data().history(peer);
			session->data().histories().sendRequest(
				history,
				Data::Histories::RequestType::Delete,
				[=](Fn<void()> finish) {
				const auto onDone = [=](const MTPmessages_AffectedMessages &result) {
					done(result, finish);
				};
				const auto onFail = [=](const MTP::Error &error) {
					fail(error, finish);
				};
				if (const auto channel = peer->asChannel()) {
					return session->api()
						.request(MTPchannels_DeleteMessages(channel->inputChannel(), MTP_vector<MTPint>(ids)))
						.done(onDone)
						.fail(onFail)
						.handleFloodErrors()
						.send();
				}
				using Flag = MTPmessages_DeleteMessages::Flag;
				return session->api()
					.request(MTPmessages_DeleteMessages(MTP_flags(Flag::f_revoke), MTP_vector<MTPint>(ids)))
					.done(onDone)
					.fail(onFail)
					.handleFloodErrors()
					.send();
			});
		});
	});

	*requestNext = crl::guard(session, [=](MsgId from)
	{
		const auto next = weakRequest.lock();
		Expects(next != nullptr);
		using Flag = MTPmessages_Search::Flag;
		auto request = MTPmessages_Search(
			MTP_flags(Flag::f_from_id),
			peer->input(),
			MTP_string(),
			MTP_inputPeerSelf(),
			MTPInputPeer(),
			MTPVector<MTPReaction>(),
			MTP_int(0),
			// top_msg_id
			MTP_inputMessagesFilterEmpty(),
			MTP_int(0),
			// min_date
			MTP_int(0),
			// max_date
			MTP_int(from.bare),
			MTP_int(0),
			// add_offset
			MTP_int(100),
			MTP_int(0),
			// max_id
			MTP_int(0),
			// min_id
			MTP_long(0)); // hash

		session->api()
			.request(std::move(request))
			.done([=](const Api::HistoryRequestResult &result)
			{
				auto parsed = Api::ParseHistoryResult(peer, from, Data::LoadDirection::Before, result);
				MsgId minId;
				int batchCount = 0;
				for (const auto &id : parsed.messageIds) {
					if (!minId || id < minId) minId = id;
					collected->push_back(id);
					++batchCount;
				}
				DEBUG_LOG(("Batch found %1 my messages, total %2").arg(batchCount).arg(collected->size()));
				if (parsed.messageIds.size() == 100 && minId) {
					(*next)(minId - MsgId(1));
				} else {
					DEBUG_LOG(("Found %1 my messages in this chat (SEARCH)").arg(collected->size()));
					(*removeNext)(0);
				}
			})
			.fail([=](const MTP::Error &error) { DEBUG_LOG(("History fetch failed: %1").arg(error.type())); })
			.send();
	});

	(*requestNext)(MsgId(0));
}

Fn<void()> DeleteMyMessagesHandler(not_null<Window::SessionController*> controller, not_null<PeerData*> peer) {
	return [=]
	{
		if (controller->showFrozenError()) {
			return;
		}
		controller->show(Ui::MakeConfirmBox({
			.text = tr::extras_DeleteOwnMessagesConfirmation(tr::now),
			.confirmed =
			[=](Fn<void()> &&close)
			{
				close();
				ExtrasDeleteMessages::scheduleDeleteOwnMessages(controller, peer, [=] {
					DeleteMyMessagesAfterConfirm(peer);
				});
			},
			.confirmText = tr::lng_box_delete(),
			.cancelText = tr::lng_cancel(),
			.confirmStyle = &st::attentionBoxButton,
		}));
	};
}

}

Ui::PopupMenu *contextMenuTarget(
		ContextMenuVisibility state,
		not_null<Ui::PopupMenu*> menu) {
	if (state == ContextMenuVisibility::Hidden) {
		return nullptr;
	}
	if (state == ContextMenuVisibility::Visible
		|| menu->objectName() == u"extras.contextMenuMore"_q) {
		return menu.get();
	}
	for (const auto &action : menu->items()) {
		if (action->objectName() == u"extras.contextMenuMore"_q) {
			return menu->ensureSubmenu(action.get(), menu->st()).get();
		}
	}
	Ui::PopupMenu *submenu = nullptr;
	const auto add = Ui::Menu::CreateAddActionCallback(menu);
	const auto action = add(Window::PeerMenuCallback::Args{
		.text = tr::lng_profile_action_short_more(tr::now),
		.icon = &st::extrasMoreMenuIcon,
		.fillSubmenu = [&](not_null<Ui::PopupMenu*> more) {
			submenu = more.get();
			more->setObjectName(u"extras.contextMenuMore"_q);
		},
	});
	action->setObjectName(u"extras.contextMenuMore"_q);
	return submenu;
}

void AddExtrasActions(PeerData *peerData,
							   Data::Thread *thread,
							   not_null<Window::SessionController*> sessionController,
							   const Window::PeerMenuCallback &addCallback) {
	if (!peerData) {
		return;
	}

	const auto &settings = ExtrasSettings::getInstance();
	const auto user = peerData->asUser();
	const auto showFilters = settings.filtersEnabled()
		&& (!user || user->isBot());
	const auto saveDeletedMessages = settings.saveDeletedMessages()
		&& !peerData->isSelf();
	if (!showFilters && !saveDeletedMessages) {
		return;
	}

	const auto topic = peerData->isForum() && thread ? thread->asTopic() : nullptr;
	const auto topicId = topic ? topic->rootId().bare : 0;

	addCallback(Window::PeerMenuCallback::Args{
		.text = u"AstraGram"_q,
		.handler = nullptr,
		.icon = &st::menuIconGroupReactions,
		.fillSubmenu = [=](not_null<Ui::PopupMenu*> menu) {
			const auto addAction = Ui::Menu::CreateAddActionCallback(menu);
			if (showFilters) {
				addAction(
					tr::extras_ViewFiltersMenuText(tr::now),
					[=]
					{
						sessionController->dialogId = getDialogIdFromPeer(peerData);
						sessionController->showExclude = true;
						sessionController->shadowBan = false;
						sessionController->showSettings(Settings::ExtrasFiltersList::Id());
					},
					&st::menuIconAddToFolder);
			}
			const auto filteredToggleShown = FiltersController::filteredMessagesShown(peerData);
			if (filteredToggleShown) {
				addAction(
					*filteredToggleShown
						? tr::extras_HideFilteredMessagesMenuText(tr::now)
						: tr::extras_ShowFilteredMessagesMenuText(tr::now),
					[=]
					{
						FiltersController::toggleFilteredMessagesShown(peerData);
					},
					*filteredToggleShown
						? &st::menuIconCaptionHide
						: &st::menuIconCaptionShow);
			}
			if (!saveDeletedMessages) {
				return;
			}
			addAction(
				tr::extras_ViewDeletedMenuText(tr::now),
				[=]
				{
					if (const auto window = sessionController->session().tryResolveWindow()) {
						window->showSection(std::make_shared<MessageHistory::SectionMemento>(
							peerData,
							nullptr,
							topicId));
					}
				},
				&st::menuIconArchive);
			if (showFilters || filteredToggleShown.value_or(false)) addAction({ .isSeparator = true });
			addAction({
				.text = tr::extras_ClearDeletedMenuText(tr::now),
				.handler = ClearDeletedMessagesHandler(sessionController, peerData, topicId),
				.icon = &st::menuIconClearAttention,
				.isAttention = true,
			});
		},
	});
}

void AddJumpToBeginningAction(PeerData *peerData,
							  Data::Thread *thread,
							  not_null<Window::SessionController*> sessionController,
							  const Window::PeerMenuCallback &addCallback) {
	const auto user = peerData->asUser();
	const auto group = peerData->isChat() ? peerData->asChat() : nullptr;
	const auto chat = peerData->isMegagroup()
						  ? peerData->asMegagroup()
						  : peerData->isChannel()
								? peerData->asChannel()
								: nullptr;
	const auto topic = peerData->isForum() ? thread->asTopic() : nullptr;
	if (!user && !group && !chat && !topic) {
		return;
	}
	if (topic && topic->creating()) {
		return;
	}

	const auto controller = sessionController;
	const auto jumpToDate = [=](auto history, auto callback)
	{
		const auto weak = base::make_weak(controller);
		controller->session().api().resolveJumpToDate(
			history,
			QDate(2013, 8, 1),
			[=](not_null<PeerData*> peer, MsgId id)
			{
				if (!weak.get()) {
					return;
				}
				// “频道已创建”（ID 1）被删除时接口返回 0，会滚到底部，改为跳到 ID 2。
				if (id.bare == 0) {
					id = MsgId(2);
				}
				callback(peer, id);
			});
	};

	const auto showPeerHistory = [=](auto peer, MsgId id)
	{
		controller->showPeerHistory(
			peer,
			Window::SectionShow::Way::Forward,
			id);
	};

	const auto showTopic = [=](auto topic, MsgId id)
	{
		controller->showTopic(
			topic,
			id,
			Window::SectionShow::Way::Forward);
	};

	addCallback(
		tr::extras_JumpToBeginning(tr::now),
		[=]
		{
			if (user) {
				jumpToDate(controller->session().data().history(user), showPeerHistory);
			} else if (group && !chat) {
				jumpToDate(controller->session().data().history(group), showPeerHistory);
			} else if (chat && !topic) {
				if (!chat->migrateFrom() && chat->availableMinId() == 1) {
					showPeerHistory(chat, 1);
				} else {
					jumpToDate(controller->session().data().history(chat), showPeerHistory);
				}
			} else if (topic) {
				if (topic->isGeneral()) {
					showTopic(topic, 1);
				} else {
					jumpToDate(
						topic,
						[=](not_null<PeerData*>, MsgId id)
						{
							showTopic(topic, id);
						});
				}
			}
		},
		&st::extrasToBeginningMenuIcon);
}

void AddOpenChannelAction(PeerData *peerData,
						  not_null<Window::SessionController*> sessionController,
						  const Window::PeerMenuCallback &addCallback) {
	if (!peerData || !peerData->isMegagroup()) {
		return;
	}

	const auto chat = peerData->asMegagroup()->discussionLink();
	if (!chat) {
		return;
	}

	addCallback(
		tr::lng_context_open_channel(tr::now),
		[=]
		{
			sessionController->showPeerHistory(chat, Window::SectionShow::Way::Forward);
		},
		&st::menuIconChannel);
}

void AddShadowBanAction(PeerData *peerData,
						const Window::PeerMenuCallback &addCallback) {
	const auto &settings = ExtrasSettings::getInstance();
	if (!peerData || !(peerData->isUser() || peerData->isBroadcast()) || !settings.filtersEnabled()) {
		return;
	}

	if (const auto user = peerData->asUser()) {
		if (user->isSelf()) {
			return;
		}
	}

	const auto realId = getDialogIdFromPeer(peerData);
	const auto shadowBanned = ExtrasSettings::getInstance().isShadowBanned(realId);
	const auto toggleShadowBan = [=]
	{
		if (shadowBanned) {
			ExtrasSettings::getInstance().removeShadowBan(realId);
		} else {
			ExtrasSettings::getInstance().addShadowBan(realId);
		}
	};

	addCallback({
		.text = (shadowBanned
					 ? tr::extras_FiltersQuickUnshadowBan(tr::now)
					 : tr::extras_FiltersQuickShadowBan(tr::now)),
		.handler = toggleShadowBan,
		.icon = shadowBanned ? &st::menuIconShowInChat : &st::menuIconStealth,
	});
}

void AddDeleteOwnMessagesAction(PeerData *peerData,
								Data::ForumTopic *topic,
								not_null<Window::SessionController*> sessionController,
								const Window::PeerMenuCallback &addCallback) {
	if (topic) {
		return;
	}
	if (const auto chat = peerData->asChat()) {
		if (!chat->amIn()) {
			return;
		}
	} else if (const auto channel = peerData->asChannel()) {
		if (!channel->isMegagroup() || !channel->amIn()) {
			return;
		}
	} else {
		return;
	}
	addCallback(
		tr::extras_DeleteOwnMessages(tr::now),
		DeleteMyMessagesHandler(sessionController, peerData),
		&st::menuIconTTL);
}

void AddHistoryAction(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	if (item->hideEditedBadge()) {
		return;
	}

	const auto edited = item->Get<HistoryMessageEdited>();
	if (!edited) {
		return;
	}

	const auto has = ExtrasMessages::hasRevisions(item);
	if (!has) {
		return;
	}

	menu->addAction(
		tr::extras_EditsHistoryMenuText(tr::now),
		[=]
		{
			if (const auto window = item->history()->session().tryResolveWindow()) {
				window->showSection(
					std::make_shared<MessageHistory::SectionMemento>(item->history()->peer, item, 0));
			}
		},
		&st::extrasEditsHistoryIcon);
}

void AddUserMessagesAction(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	const auto &settings = ExtrasSettings::getInstance();
	if (!item->isHistoryEntry()) {
		return;
	}

	if (!item->history()->peer->isChat() && !item->history()->peer->isMegagroup()) {
		return;
	}
	const auto target = contextMenuTarget(settings.showUserMessagesInContextMenu(), menu);
	if (!target) {
		return;
	}
	menu = target;
	menu->addAction(
		tr::extras_UserMessagesMenuText(tr::now),
		[=]
		{
			const auto controller = item->history()->session().tryResolveWindow();
			if (!controller) {
				return;
			}
			const auto peer = item->history()->peer;
			const auto key = (peer && !peer->isUser())
				? item->topic()
					? Dialogs::Key{item->topic()}
					: Dialogs::Key{item->history()}
				: Dialogs::Key{item->history()};
			controller->searchInChat(key, item->from());
		},
		&st::menuIconTTL);
}

void AddMessageDetailsAction(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	const auto &settings = ExtrasSettings::getInstance();
	if (item->isLocal()) {
		return;
	}
	const auto target = contextMenuTarget(settings.showMessageDetailsInContextMenu(), menu);
	if (!target) {
		return;
	}
	menu = target;

	const auto view = item->mainView();
	const auto forwarded = item->Get<HistoryMessageForwarded>();
	const auto views = item->Get<HistoryMessageViews>();
	const auto media = item->media();

	const auto isSticker = media && media->document() && media->document()->sticker();

	const auto emojiPacks = HistoryView::CollectEmojiPacks(item, HistoryView::EmojiPacksSource::Message);
	auto containsSingleCustomEmojiPack = emojiPacks.size() == 1;
	if (!containsSingleCustomEmojiPack && emojiPacks.size() > 1) {
		const auto author = emojiPacks.front().id >> 32;
		auto sameAuthor = true;
		for (const auto &pack : emojiPacks) {
			if (pack.id >> 32 != author) {
				sameAuthor = false;
				break;
			}
		}

		containsSingleCustomEmojiPack = sameAuthor;
	}

	const auto isForwarded = forwarded && !forwarded->story && forwarded->psaType.isEmpty();

	const auto messageId = QString::number(item->id.bare);
	const auto messageDate = base::unixtime::parse(item->date());
	const auto messageEditDate = base::unixtime::parse(view ? view->displayedEditDate() : TimeId(0));

	const auto messageForwardedDate =
		isForwarded && forwarded
			? base::unixtime::parse(forwarded->originalDate)
			: QDateTime();

	const auto
		messageViews = item->hasViews() && item->viewsCount() > 0 ? QString::number(item->viewsCount()) : QString();
	const auto messageForwards = views && views->forwardsCount > 0 ? QString::number(views->forwardsCount) : QString();

	const auto mediaSize = media ? getMediaSize(item) : QString();
	const auto mediaMime = media ? getMediaMime(item) : QString();
	// todo: bitrate (?)
	const auto mediaName = media ? getMediaName(item) : QString();
	const auto mediaResolution = media ? getMediaResolution(item) : QString();
	const auto mediaDC = media ? getMediaDC(item) : QString();

	const auto hasAnyPostField =
		!messageViews.isEmpty() ||
		!messageForwards.isEmpty();

	const auto hasAnyMediaField =
		!mediaSize.isEmpty() ||
		!mediaMime.isEmpty() ||
		!mediaName.isEmpty() ||
		!mediaResolution.isEmpty() ||
		!mediaDC.isEmpty();

	const auto callback = Ui::Menu::CreateAddActionCallback(menu);

	callback(Window::PeerMenuCallback::Args{
		.text = tr::extras_MessageDetailsPC(tr::now),
		.handler = nullptr,
		.icon = &st::menuIconInfo,
		.fillSubmenu = [&](not_null<Ui::PopupMenu*> menu2)
		{
			const auto addPackAuthor = [&](uint64 packId) {
				const auto authorId = getUserIdFromPackId(packId);
				if (authorId == 0) {
					return;
				}
				menu2->addAction(Ui::ContextActionStickerAuthor(
					menu2->menu(),
					&item->history()->session(),
					authorId
				));
			};

			if (hasAnyPostField) {
				if (!messageViews.isEmpty()) {
					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconShowInChat,
						tr::extras_MessageDetailsViewsPC(tr::now),
						messageViews
					));
				}

				if (!messageForwards.isEmpty()) {
					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconViewReplies,
						tr::extras_MessageDetailsSharesPC(tr::now),
						messageForwards
					));
				}

				menu2->addSeparator();
			}

			menu2->addAction(Ui::ContextActionWithSubText(
				menu2->menu(),
				st::menuIconInfo,
				QString("ID"),
				messageId
			));

			menu2->addAction(Ui::ContextActionWithSubText(
				menu2->menu(),
				st::menuIconSchedule,
				tr::extras_MessageDetailsDatePC(tr::now),
				formatDateTime(messageDate)
			));

			if (view && view->displayedEditDate()) {
				menu2->addAction(Ui::ContextActionWithSubText(
					menu2->menu(),
					st::menuIconEdit,
					tr::extras_MessageDetailsEditedDatePC(tr::now),
					formatDateTime(messageEditDate)
				));
			}

			if (isForwarded) {
				menu2->addAction(Ui::ContextActionWithSubText(
					menu2->menu(),
					st::menuIconTTL,
					tr::extras_MessageDetailsForwardedDatePC(tr::now),
					formatDateTime(messageForwardedDate)
				));
			}

			if (media && hasAnyMediaField) {
				menu2->addSeparator();

				if (!mediaSize.isEmpty()) {
					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconDownload,
						tr::extras_MessageDetailsFileSizePC(tr::now),
						mediaSize
					));
				}

				if (!mediaMime.isEmpty()) {
					const auto mime = Core::MimeTypeForName(mediaMime);

					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconShowAll,
						tr::extras_MessageDetailsMimeTypePC(tr::now),
						mime.name()
					));
				}

				if (!mediaName.isEmpty()) {
					auto const shortified = mediaName.length() > 20 ? "…" + mediaName.right(20) : mediaName;

					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::extrasEditsHistoryIcon,
						tr::extras_MessageDetailsFileNamePC(tr::now),
						shortified,
						[=]
						{
							QGuiApplication::clipboard()->setText(mediaName);
						}
					));
				}

				if (!mediaResolution.isEmpty()) {
					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconStats,
						tr::extras_MessageDetailsResolutionPC(tr::now),
						mediaResolution
					));
				}

				if (!mediaDC.isEmpty()) {
					menu2->addAction(Ui::ContextActionWithSubText(
						menu2->menu(),
						st::menuIconBoosts,
						tr::extras_MessageDetailsDatacenterPC(tr::now),
						mediaDC
					));
				}

				if (isSticker) {
					addPackAuthor(media->document()->sticker()->set.id);
				}
			}

			if (containsSingleCustomEmojiPack) {
				addPackAuthor(emojiPacks.front().id);
			}
		},
	});
}

namespace {

bool canRepeatMessage(HistoryItem *item) {
	if (!item || !item->isHistoryEntry() || item->isService()
		|| item->isLocal() || item->id <= 0) {
		return false;
	}
	const auto history = item->history();
	const auto peer = history->peer;
	if (!peer->isUser() && !peer->isChat()
		&& !peer->isMegagroup() && !peer->isGigagroup()) {
		return false;
	}
	const auto thread = item->topic()
		? static_cast<Data::Thread*>(item->topic())
		: history.get();
	return Data::CanSend(thread, item->requiredSendRight(), false);
}

bool canRepeatMessageWithoutQuote(not_null<HistoryItem*> item) {
	if (!canRepeatMessage(item)) {
		return false;
	}
	const auto history = item->history();
	if (item->richPage()) {
		return history->session().premium()
			&& history->peer->allowsForwarding()
			&& !history->peer->isExtrasNoForwards()
			&& !item->isExtrasNoForwards();
	}
	const auto media = item->media();
	return (!media || media->webpage())
		? !item->originalText().text.isEmpty()
		: (media->photo() || media->document());
}

} // namespace

void AddRepeatMessageAction(
		not_null<Ui::PopupMenu*> menu,
		HistoryItem *item,
		HistoryView::Context context,
		bool asGroup) {
	if (!canRepeatMessage(item)) {
		return;
	}
	const auto &settings = ExtrasSettings::getInstance();
	const auto history = item->history();
	const auto peer = history->peer;
	const auto itemId = item->fullId();
	const auto repeat = [=](
			not_null<HistoryItem*> currentItem,
			bool forceNoQuote) {
		const auto session = &history->session();
		const auto itemId = currentItem->fullId();

		const auto shiftPressed = base::IsShiftPressed();
		const auto inRepliesView = (context == HistoryView::Context::Replies);
		const auto replyTo = currentItem->replyTo();
		const auto hasReply = (replyTo.messageId.msg != 0);
		const auto preserveReply = inRepliesView ? hasReply : (hasReply && shiftPressed);

		const auto sendAs = (peer->isUser() || peer->isChat() || history->peer->isMonoforum())
			? nullptr
			: session->sendAsPeers().resolveChosen(peer).get();

		const auto noForwards = !history->peer->allowsForwarding()
			|| history->peer->isExtrasNoForwards()
			|| currentItem->isExtrasNoForwards();
		const auto useNoQuote = forceNoQuote || shiftPressed
			|| (inRepliesView && !history->peer->isForum())
			|| noForwards;

		auto action = Api::SendAction(
			history,
			Api::SendOptions{ .sendAs = sendAs });
		if (history->peer->amMonoforumAdmin()) {
			action.replyTo.monoforumPeerId = currentItem->sublistPeerId();
		}
		action.clearDraft = false;

		applyGhostScheduling(session, action.options);

		if (currentItem->topic()) {
			action.replyTo.topicRootId = currentItem->topicRootId();
		}

		if (preserveReply) {
			action.replyTo.messageId = replyTo.messageId;
		}

		if (!useNoQuote) {
			const auto forwardDraft = Data::ForwardDraft{
				.ids = MessageIdsList{ itemId },
				.options = Data::ForwardOptions::PreserveInfo,
			};
			auto resolvedDraft = history->resolveForwardDraft(forwardDraft);

			if (ExtrasForward::isFullExtrasForwardNeeded(currentItem)) {
				crl::async([=]
				{
					ExtrasForward::forwardMessages(session, action, false, resolvedDraft);
				});
			} else if (ExtrasForward::isExtrasForwardNeeded(currentItem)) {
				crl::async([=]
				{
					ExtrasForward::intelligentForward(session, action, resolvedDraft);
				});
			} else {
				session->api().forwardMessages(std::move(resolvedDraft), action, [] {});
			}
			return;
		}

		if (currentItem->richPage() && session->premium() && !noForwards) {
			if (preserveReply) {
				crl::async([=] {
					ExtrasForward::forwardRichMessage(session, itemId, action);
				});
				return;
			}
			const auto forwardDraft = Data::ForwardDraft{
				.ids = MessageIdsList{ itemId },
				.options = Data::ForwardOptions::NoSenderNames,
			};
			auto resolvedDraft = history->resolveForwardDraft(forwardDraft);
			session->api().forwardMessages(
				std::move(resolvedDraft),
				action,
				[] {});
			return;
		}

		// 其余情况按原文与原媒体重新发送一条消息。
		auto message = ApiWrap::MessageToSend(action);
		if (!currentItem->originalText().text.isEmpty()) {
			message.textWithTags = {
				currentItem->originalText().text,
				TextUtilities::ConvertEntitiesToTextTags(
					currentItem->originalText().entities),
			};
		}
		const auto media = currentItem->media();
		if (!media || media->webpage()) {
			session->api().sendMessage(std::move(message));
			return;
		}
		if (const auto photo = media->photo()) {
			Api::SendExistingPhoto(std::move(message), photo);
		} else if (const auto document = media->document()) {
			Api::SendExistingDocument(std::move(message), document);
		}
	};

	if (const auto target = contextMenuTarget(
			settings.showRepeatMessageInContextMenu(), menu)) {
		target->addAction(tr::extras_RepeatMessage(tr::now), [=] {
			const auto current = history->owner().message(itemId);
			if (canRepeatMessage(current)) {
				repeat(current, false);
			}
		}, &st::extrasRepeatMenuIcon);
	}

	if (settings.showRepeatMessageNoQuoteInContextMenu() == ContextMenuVisibility::Hidden) {
		return;
	}
	const auto ids = asGroup
		? history->owner().itemOrItsGroup(item)
		: MessageIdsList{ itemId };
	const auto resolveCopies = [=] {
		auto items = history->owner().idsToItems(ids);
		if (items.size() != ids.size()
			|| !ranges::all_of(items, canRepeatMessageWithoutQuote)) {
			return HistoryItemsList();
		}
		return items;
	};
	if (resolveCopies().empty()) {
		return;
	}
	if (const auto target = contextMenuTarget(
			settings.showRepeatMessageNoQuoteInContextMenu(), menu)) {
		target->addAction(tr::extras_RepeatMessageNoQuote(tr::now), [=] {
			// 点击时重新检查整组，避免消息删除或权限变化后只发送半组。
			for (const auto current : resolveCopies()) {
				repeat(current, true);
			}
		}, &st::extrasRepeatMenuIcon);
	}
}

void AddReadUntilAction(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	const auto group = item->history()->owner().groups().find(item);
	const auto readItem = group ? group->items.back().get() : item;
	if (!readItem->isHistoryEntry()
		|| readItem->isLocal()
		|| readItem->out()
		|| readItem->isDeleted()
		|| readItem->history()->peer->isSelf()) {
		return;
	}

	const auto &ghost = ExtrasSettings::ghost(&readItem->history()->session());
	if (ghost.sendReadMessages()) {
		return;
	}
	const auto session = &readItem->history()->session();
	const auto peer = readItem->history()->peer;
	const auto itemId = readItem->fullId();

	menu->addAction(
		tr::extras_ReadUntilMenuText(tr::now),
		[=]
		{
			const auto currentItem = session->data().message(itemId);
			if (!currentItem) {
				return;
			}
			readHistory(currentItem);
			const auto media = currentItem->media();
			if (media
				&& media->ttlSeconds() <= 0
				&& currentItem->unsupportedTTL() <= 0
				&& !currentItem->out()) {
				const auto ids = MTP_vector<MTPint>(1, MTP_int(currentItem->id));
				if (const auto channel = peer->asChannel()) {
					session->api().request(
						MTPchannels_ReadMessageContents(
						channel->inputChannel(),
						ids)).send();
				} else {
					session->api().request(
						MTPmessages_ReadMessageContents(ids)
					).done([=](const MTPmessages_AffectedMessages &result)
					{
						session->api().applyAffectedMessages(peer, result);
					}).send();
				}
				currentItem->markContentsRead();
			}
		},
		&st::menuIconShowInChat);
}

void AddBurnAction(not_null<Ui::PopupMenu*> menu, HistoryItem *item) {
	if (!item->media() || (item->media()->ttlSeconds() <= 0 && item->unsupportedTTL() <= 0) || item->out() ||
		!item->hasUnreadMediaFlag()) {
		return;
	}
	const auto session = &item->history()->session();
	const auto peer = item->history()->peer;
	const auto itemId = item->fullId();

	menu->addAction(
		tr::extras_ExpireMediaContextMenuText(tr::now),
		[=]
		{
			const auto currentItem = session->data().message(itemId);
			if (!currentItem) {
				return;
			}
			const auto ids = MTP_vector<MTPint>(1, MTP_int(currentItem->id));

			session->api().request(MTPmessages_ReadMessageContents(
					ids
				)).done([=](const MTPmessages_AffectedMessages &result)
				{
					session->api().applyAffectedMessages(peer, result);
					if (const auto currentItem = session->data().message(itemId)) {
						currentItem->markContentsRead();
					}
				}).send();
		},
		&st::menuIconTTLAny);
}

void AddVideoCoverAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		HistoryItem *item,
		not_null<DocumentData*> document) {
	if (!item || !ExtrasVideoCover::hasCover(item, document)) {
		return;
	}
	const auto itemId = item->fullId();
	menu->addAction(tr::extras_ContextVideoCover(tr::now), [=] {
		// 菜单打开期间消息可能被删除，点击时重新查找。
		if (const auto item = document->owner().message(itemId)) {
			ExtrasVideoCover::showCover(controller, item, document);
		}
	}, &st::menuIconPhoto);
}

void AddCreateFilterAction(not_null<Ui::PopupMenu*> menu,
						   not_null<Window::SessionController*> controller,
						   HistoryItem *item,
						   const QString &selectedText) {
	const auto &settings = ExtrasSettings::getInstance();
	if (!settings.filtersEnabled()) {
		return;
	}

	if (!item || selectedText.isEmpty()) {
		return;
	}
	const auto target = contextMenuTarget(settings.showAddFilterInContextMenu(), menu);
	if (!target) {
		return;
	}
	menu = target;

	menu->addAction(
		tr::extras_RegexFilterQuickAdd(tr::now),
		[=]
		{
			RegexFilter filter;
			filter.text = selectedText.toStdString();
			filter.enabled = true;
			filter.caseInsensitive = true;
			filter.reversed = false;

			controller->show(Settings::RegexEditBox(&filter, {}, getDialogIdFromPeer(item->history()->peer), true));
		},
		&st::menuIconAddToFolder);
}

} // namespace ExtrasUi
