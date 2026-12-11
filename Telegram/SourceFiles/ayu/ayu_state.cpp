// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ayu_state.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/utils/telegram_helpers.h"
#include "data/data_peer_id.h"
#include "main/main_session.h"

namespace AyuState {

std::unordered_map<PeerId, std::unordered_set<MsgId>> hiddenMessages;
Main::Session *disableGhostModeOnStoryCloseSession = nullptr;

void hide(PeerId peerId, MsgId messageId) {
	hiddenMessages[peerId].insert(messageId);
}

void hide(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	hide(peer->id, item->id);

	const ID userId = peer->session().userId().bare & PeerId::kChatTypeMask;
	AyuDatabase::addHiddenMessage(
		userId,
		static_cast<ID>(peer->id.value),
		getDialogIdFromPeer(peer),
		item->id.bare);
}

bool isHidden(PeerId peerId, MsgId messageId) {
	const auto it = hiddenMessages.find(peerId);
	if (it != hiddenMessages.end()) {
		return it->second.contains(messageId);
	}
	return false;
}

bool isHidden(not_null<HistoryItem*> item) {
	return isHidden(item->history()->peer->id, item->id);
}

void loadAll() {
	for (const auto &message : AyuDatabase::getAllHiddenMessages()) {
		const auto peer = PeerId(PeerIdHelper(BareId(message.peerId)));
		hiddenMessages[peer].insert(MsgId(message.messageId));
	}
}

void setDisableGhostModeOnStoryClose(Main::Session *session) {
	disableGhostModeOnStoryCloseSession = session;
}

void disableGhostModeOnStoryClose(Main::Session *session) {
	if (disableGhostModeOnStoryCloseSession != session) {
		return;
	}
	disableGhostModeOnStoryCloseSession = nullptr;
	if (session) {
		AyuSettings::ghost(session).setGhostModeEnabled(false);
	}
}

}
