// Copyright 2023 The Forgotten Server Authors. All rights reserved.
// Use of this source code is governed by the GPL-2.0 License that can be found in the LICENSE file.

#ifndef FS_PROTOCOLGAME_H
#define FS_PROTOCOLGAME_H

#include "chat.h"
#include "creature.h"
#include "protocol.h"
#include "tasks.h"

class Container;
class Game;
class NetworkMessage;
class Player;
class ProtocolGame;
class Tile;

using ProtocolGame_ptr = std::shared_ptr<ProtocolGame>;

extern Game g_game;

struct TextMessage
{
	MessageClasses type = MESSAGE_STATUS_DEFAULT;
	std::string text;
	Position position;
	uint16_t channelId;
	struct
	{
		int32_t value = 0;
		TextColor_t color;
	} primary, secondary;

	TextMessage() = default;
	TextMessage(MessageClasses type, std::string text) : type(type), text(std::move(text)) {}
};

struct ColoredText
{
	std::string text;
	Position position;
	TextColor_t color;

	ColoredText() = default;
	ColoredText(std::string text, Position position, TextColor_t color) :
	    text(std::move(text)), position(position), color(color)
	{}
};

// The numeric limits of the 7.x stats packet (0xA0) and the scaling that gets
// a bigger number through them; the one place for both. A client that took the
// matching feature is sent the untouched value instead
// (ProtocolGame::offerWideStats).
namespace tfs::statswire {

// hit points and mana are u16 pairs
inline constexpr uint64_t POOL_LIMIT = std::numeric_limits<uint16_t>::max();
// experience is a u32, but the 7.6 client debugs above the signed half
inline constexpr uint64_t EXPERIENCE_LIMIT = std::numeric_limits<int32_t>::max();

// The smallest power of ten that brings value down to limit.
constexpr uint64_t factor(uint64_t value, uint64_t limit)
{
	uint64_t factor = 1;
	while (value / factor > limit) {
		factor *= 10;
	}
	return factor;
}

} // namespace tfs::statswire

class ProtocolGame final : public Protocol
{
public:
	// static protocol information
	enum
	{
		server_sends_first = true
	};
	enum
	{
		protocol_identifier = 0
	}; // Not required as we send first
	enum
	{
		use_checksum = false
	};
	static const char* protocol_name() { return "gameworld protocol"; }

	explicit ProtocolGame(Connection_ptr connection) : Protocol(connection) {}

	void login(uint32_t characterId, uint32_t accountId, OperatingSystem_t operatingSystem);
	void logout(bool displayEffect, bool forced);

	uint16_t getVersion() const { return version; }

private:
	ProtocolGame_ptr getThis() { return std::static_pointer_cast<ProtocolGame>(shared_from_this()); }
	void connect(uint32_t playerId, OperatingSystem_t operatingSystem);
	void disconnectClient(const std::string& message) const;
	void writeToOutputBuffer(const NetworkMessage& msg);

	void release() override;

	void checkCreatureAsKnown(uint32_t id, bool& known, uint32_t& removedKnown);

	bool canSee(int32_t x, int32_t y, int32_t z) const;
	bool canSee(const Creature*) const;
	bool canSee(const Position& pos) const;

	// we have all the parse methods
	void parsePacket(NetworkMessage& msg) override;
	void onRecvFirstMessage(NetworkMessage& msg) override;

	// Parse methods
	void parseAutoWalk(NetworkMessage& msg);
	void parseSetOutfit(NetworkMessage& msg);
	void parseSay(NetworkMessage& msg);
	void parseLookAt(NetworkMessage& msg);
	void parseLookInBattleList(NetworkMessage& msg);
	void parseFightModes(NetworkMessage& msg);
	void parseAttack(NetworkMessage& msg);
	void parseFollow(NetworkMessage& msg);

	void parseBugReport(NetworkMessage& msg);
	void parseDebugAssert(NetworkMessage& msg);
	void parseRuleViolationReport(NetworkMessage& msg);

	void parseThrow(NetworkMessage& msg);
	void parseUseItemEx(NetworkMessage& msg);
	void parseUseWithCreature(NetworkMessage& msg);
	void parseUseItem(NetworkMessage& msg);
	void parseCloseContainer(NetworkMessage& msg);
	void parseUpArrowContainer(NetworkMessage& msg);
	void parseUpdateContainer(NetworkMessage& msg);
	void parseTextWindow(NetworkMessage& msg);
	void parseHouseWindow(NetworkMessage& msg);

	void parseLookInShop(NetworkMessage& msg);
	void parsePlayerPurchase(NetworkMessage& msg);
	void parsePlayerSale(NetworkMessage& msg);

	void parseInviteToParty(NetworkMessage& msg);
	void parseJoinParty(NetworkMessage& msg);
	void parseRevokePartyInvite(NetworkMessage& msg);
	void parsePassPartyLeadership(NetworkMessage& msg);
	void parseEnableSharedPartyExperience(NetworkMessage& msg);

	void parseBrowseField(NetworkMessage& msg);

	// trade methods
	void parseRequestTrade(NetworkMessage& msg);
	void parseLookInTrade(NetworkMessage& msg);

	// VIP methods
	void parseAddVip(NetworkMessage& msg);
	void parseRemoveVip(NetworkMessage& msg);
	void parseEditVip(NetworkMessage& msg);

	void parseRotateItem(NetworkMessage& msg);

	// Channel tabs
	void parseChannelInvite(NetworkMessage& msg);
	void parseChannelExclude(NetworkMessage& msg);
	void parseOpenChannel(NetworkMessage& msg);
	void parseOpenPrivateChannel(NetworkMessage& msg);
	void parseCloseChannel(NetworkMessage& msg);

	// Send functions
	void sendChannelMessage(const std::string& author, const std::string& text, SpeakClasses type, uint16_t channel);
	void sendChannelEvent(uint16_t channelId, const std::string& playerName, ChannelEvent_t channelEvent);
	void sendClosePrivate(uint16_t channelId);
	void sendCreatePrivateChannel(uint16_t channelId, const std::string& channelName);
	void sendChannelsDialog();
	void sendChannel(uint16_t channelId, const std::string& channelName, const UsersMap* channelUsers,
	                 const InvitedMap* invitedUsers);
	void sendOpenPrivateChannel(const std::string& receiver);
	bool openMessageWindow(const std::string& sender);
	void sendToChannel(const Creature* creature, SpeakClasses type, const std::string& text, uint16_t channelId);
	void sendLogMessage(const std::string& text);
	void sendPrivateMessage(const Player* speaker, SpeakClasses type, const std::string& text);
	void sendPrivateMessage(const std::string& speaker, SpeakClasses type, const std::string& text);
	void sendPrivateMessageFrom(const Creature* speaker, const std::string& text);
	void sendIcons(uint32_t icons);
	void sendFYIBox(const std::string& message);

	void sendDistanceShoot(const Position& from, const Position& to, uint8_t type);
	void sendColoredText(const ColoredText& coloredText);
	void sendWorldLight(LightInfo lightInfo);
	void sendMagicEffect(const Position& pos, uint8_t type);
	void sendCreatureHealth(const Creature* creature);
	void sendSkills();
	void sendPing();
	void sendCreatureTurn(const Creature* creature, uint32_t stackpos);
	void sendCreatureSay(const Creature* creature, SpeakClasses type, const std::string& text,
	                     const Position* pos = nullptr);

	void sendCancelWalk();
	void sendChangeSpeed(const Creature* creature, uint32_t speed);
	void sendCancelTarget();
	void sendCreatureOutfit(const Creature* creature, const Outfit_t& outfit);
	void sendStats();
	void offerWideStats();
	void noticeStatsFactors();
	void noticeStatsFactor(std::string_view name, uint64_t value, uint64_t limit, uint64_t& shownFactor);
	void sendExperienceTracker(int64_t rawExp, int64_t finalExp);
	void sendClientFeatures();
	void sendTextMessage(const TextMessage& message);
	void sendReLoginWindow(uint8_t unfairFightReduction);

	void sendTutorial(uint8_t tutorialId);
	void sendAddMarker(const Position& pos, uint8_t markType, const std::string& desc);

	void sendCreatureWalkthrough(const Creature* creature, bool walkthrough);
	void sendCreatureShield(const Creature* creature);
	void sendCreatureSkull(const Creature* creature);

	void sendShop(Npc* npc, const ShopInfoList& itemList);
	void sendCloseShop();
	void sendSaleItemList(const std::list<ShopInfo>& shop);
	void sendResourceBalance(const ResourceTypes_t resourceType, uint64_t amount);
	void sendStoreBalance();
	void sendTradeItemRequest(const std::string& traderName, const Item* item, bool ack);
	void sendCloseTrade();

	void sendTextWindow(uint32_t windowTextId, Item* item, uint16_t maxlen, bool canWrite);
	void sendTextWindow(uint32_t windowTextId, uint32_t itemId, const std::string& text);
	void sendHouseWindow(uint32_t windowTextId, const std::string& text);
	void sendCombatAnalyzer(CombatType_t type, int32_t amount, DamageAnalyzerImpactType impactType,
	                        const std::string& target);
	void sendOutfitWindow();

	void sendUpdatedVIPStatus(uint32_t guid, VipStatus_t newStatus);
	void sendVIP(uint32_t guid, const std::string& name, const std::string& description, uint32_t icon, bool notify,
	             VipStatus_t status);
	void sendVIPEntries();

	void sendItemClasses();



	void sendCreatureLight(const Creature* creature);

	void sendCreatureSquare(const Creature* creature, SquareColor_t color);

	void sendSpellCooldown(uint8_t spellId, uint32_t time);
	void sendSpellGroupCooldown(SpellGroup_t groupId, uint32_t time);
	void sendUseItemCooldown(uint32_t time);
	void sendSupplyUsed(const uint16_t clientId);

	// tiles
	void sendMapDescription(const Position& pos);

	bool misplacesNewTopItem() const;
	void sendAddTileItem(const Position& pos, uint32_t stackpos, const Item* item);
	void sendUpdateTileItem(const Position& pos, uint32_t stackpos, const Item* item);
	void sendRemoveTileThing(const Position& pos, uint32_t stackpos);
	void sendUpdateTileCreature(const Position& pos, uint32_t stackpos, const Creature* creature);
	void sendRemoveTileCreature(const Creature* creature, const Position& pos, uint32_t stackpos);
	void sendUpdateTile(const Tile* tile, const Position& pos);

	void sendUpdateCreatureIcons(const Creature* creature);

	void sendAddCreature(const Creature* creature, const Position& pos, int32_t stackpos,
	                     MagicEffectClasses magicEffect = CONST_ME_NONE);
	void sendMoveCreature(const Creature* creature, const Position& newPos, int32_t newStackPos, const Position& oldPos,
	                      int32_t oldStackPos, bool teleport);

	// containers
	void sendAddContainerItem(uint8_t cid, uint16_t slot, const Item* item);
	void sendUpdateContainerItem(uint8_t cid, uint16_t slot, const Item* item);
	void sendRemoveContainerItem(uint8_t cid, uint16_t slot, const Item* lastItem);

	void sendContainer(uint8_t cid, const Container* container, bool hasParent, uint16_t firstIndex);
	void sendEmptyContainer(uint8_t cid);
	void sendCloseContainer(uint8_t cid);

	// inventory
	void sendInventoryItem(slots_t slot, const Item* item);
	void sendItems();

	// messages

	// session end

	// Help functions

	// translate a tile to client-readable format
	void GetTileDescription(const Tile* tile, NetworkMessage& msg);

	// translate a floor to client-readable format
	void GetFloorDescription(NetworkMessage& msg, int32_t x, int32_t y, int32_t z, int32_t width, int32_t height,
	                         int32_t offset, int32_t& skip);

	// translate a map area to client-readable format
	void GetMapDescription(int32_t x, int32_t y, int32_t z, int32_t width, int32_t height, NetworkMessage& msg);

	void AddCreature(NetworkMessage& msg, const Creature* creature, bool known, uint32_t remove);
	void AddPlayerStats(NetworkMessage& msg);
	void AddStatementId(NetworkMessage& msg);
	void AddOutfit(NetworkMessage& msg, const Outfit_t& outfit);
	void AddPlayerSkills(NetworkMessage& msg);
	void AddWorldLight(NetworkMessage& msg, LightInfo lightInfo);
	void AddCreatureLight(NetworkMessage& msg, const Creature* creature);

	// tiles
	static void RemoveTileThing(NetworkMessage& msg, const Position& pos, uint32_t stackpos);

	void MoveUpCreature(NetworkMessage& msg, const Creature* creature, const Position& newPos, const Position& oldPos);
	void MoveDownCreature(NetworkMessage& msg, const Creature* creature, const Position& newPos,
	                      const Position& oldPos);

	// shop
	void AddShopItem(NetworkMessage& msg, const ShopInfo& item);

	// otclient
	void parseExtendedOpcode(NetworkMessage& msg);

	friend class Player;

	std::unordered_set<uint32_t> knownCreatureSet;
	// whose private chat window this session was told to open (see openMessageWindow)
	std::unordered_set<std::string> privateWindows;
	Player* player = nullptr;

	uint32_t eventConnect = 0;
	uint16_t version = CLIENT_VERSION_MIN;

	bool debugAssertSent = false;
	bool acceptPackets = false;
	// set once the client has been handed GameDoubleHealth (see offerWideStats):
	// hit points and mana then leave as u32 instead of the 7.x u16 pairs.
	bool wideStats = false;
	// the same for GameDoubleExperience: experience then leaves as u64.
	bool wideExperience = false;
	// what the numbers in the last stats packet were divided by
	uint64_t shownHealthFactor = 1;
	uint64_t shownManaFactor = 1;
	uint64_t shownExperienceFactor = 1;
};

#endif // FS_PROTOCOLGAME_H
