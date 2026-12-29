/*
    Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license: https://github.com/azerothcore/azerothcore-wotlk/blob/master/LICENSE-AGPL3
*/

#include "IndividualProgression.h"
#include "naxxramas_40.h"
#include "Mail.h"
#include "ReputationMgr.h"
#include "PetDefines.h"
#include "World.h"
#include <algorithm>
#include <cctype>
#include <set>

IndividualProgression* IndividualProgression::instance()
{
    static IndividualProgression instance;
    return &instance;
}

uint8 IndividualProgression::GetPlayerProgressionFromQuests(Player* player) const
{
    if (!player || !player->IsInWorld())
        return 0;

    uint8 progressionLevel = 0;
    for (uint8 i = PROGRESSION_MOLTEN_CORE; i <= PROGRESSION_WOTLK_TIER_5; ++i)
    {
        uint32 PROGRESSION_QUEST = 66000 + i;
        if (player->GetQuestStatus(PROGRESSION_QUEST) == QUEST_STATUS_REWARDED)
            progressionLevel = i;
    }
    return progressionLevel;
}

bool IndividualProgression::hasPassedProgression(Player* player, ProgressionState state) const
{
    if (!enabled || !state || !player || !player->IsInWorld())
        return false;

    if (progressionLimit && (state > progressionLimit))
        return false;

    return sIndividualProgression->GetPlayerProgressionFromQuests(player) >= state;
}

bool IndividualProgression::isBeforeProgression(Player* player, ProgressionState state)
{
    if (!state || !player || !player->IsInWorld())
        return false;

    return sIndividualProgression->GetPlayerProgressionFromQuests(player) < state;
}

void IndividualProgression::UpdateProgressionState(Player* player, ProgressionState newState) const
{
    if (!enabled || !newState || !player || !player->IsInWorld())
        return;

    if (progressionLimit && newState > progressionLimit)
        return;

    uint8 currentState = GetPlayerProgressionFromQuests(player);
    if (newState > currentState)
    {
        for (uint8 i = currentState; i <= newState; ++i)
        {
            uint32 PROGRESSION_QUEST = 66000 + i;
            Quest const* quest = sObjectMgr->GetQuestTemplate(PROGRESSION_QUEST);

            if (!quest)
                continue;

            player->AddQuest(quest, nullptr);
            player->CompleteQuest(PROGRESSION_QUEST);
            player->RewardQuest(quest, 0, player, false, false);
        }
    }
}

void IndividualProgression::ForceUpdateProgressionState(Player* player, ProgressionState newState)
{
    if (!player || !player->IsInWorld())
        return;

    if (!newState && newState != 0)
        return;

    // remove all hidden progression quests first
    for (uint8 i = PROGRESSION_MOLTEN_CORE; i <= PROGRESSION_WOTLK_TIER_5; ++i)
    {
        uint32 PROGRESSION_QUEST = 66000 + i;
        if (player->GetQuestStatus(PROGRESSION_QUEST) == QUEST_STATUS_REWARDED)
            player->RemoveRewardedQuest(PROGRESSION_QUEST);
    }

    for (uint8 i = PROGRESSION_MOLTEN_CORE; i <= newState; ++i)
    {
        uint32 PROGRESSION_QUEST = 66000 + i;
        Quest const* quest = sObjectMgr->GetQuestTemplate(PROGRESSION_QUEST);

        if (!quest)
            continue;

        player->AddQuest(quest, nullptr);
        player->CompleteQuest(PROGRESSION_QUEST);
        player->RewardQuest(quest, 0, player, false, false);
    }

    sIndividualProgression->GrantAttunements(player, newState);
}

void IndividualProgression::CheckAdjustments(Player* player) const
{
    if (!enabled || !player || !player->IsInWorld())
        return;

    if (player->getClass() == CLASS_HUNTER)
    {
        // Remove the 15% built-in ranged haste that was added to hunters in WotLK - This lets us add haste spells back to quivers
        player->RemoveAura(RANGED_HASTE_SPELL);
        player->CastSpell(player, RANGED_HASTE_SPELL, false);
    }

    player->RemoveAura(HP_AURA_SPELL);
    player->RemoveAura(ABSORB_SPELL);
}

float IndividualProgression::ComputeVanillaAdjustment(uint8 playerLevel, float configAdjustmentValue)
{
    float adjustmentApplyPercent = (float(playerLevel) - 10.0f) / 50.0f;
    return playerLevel > 10 ? 1.0f - ((1.0f - configAdjustmentValue) * adjustmentApplyPercent) : 1;
}

// Return the highest progression level achieved by an account
uint8 IndividualProgression::GetAccountProgression(uint32 accountId)
{
    uint8 progressionLevel = 0;

    uint32 minQuest = 66000 + PROGRESSION_MOLTEN_CORE;
    uint32 maxQuest = 66000 + PROGRESSION_WOTLK_TIER_5;

    // Query rewarded hidden progression quests for all characters on the account
    QueryResult result = CharacterDatabase.Query(
        "SELECT cc.quest FROM character_queststatus_rewarded cc JOIN characters c ON cc.guid = c.guid WHERE c.account = {} AND cc.quest BETWEEN {} AND {};",
        accountId, minQuest, maxQuest);

    if (result)
    {
        do
        {
            uint32 questId = (*result)[0].Get<uint32>();
            uint8 level = uint8(questId - 66000);
            if (level > progressionLevel)
                progressionLevel = level;
        } while (result->NextRow());
    }
    return progressionLevel;
}

void IndividualProgression::UpdateAccountReputation(uint32 factionId, uint32 accountId, Player* player)
{
    if (!factionId || !accountId || !player || !player->IsInWorld())
        return;

    Group* group = player->GetGroup();
    uint32 account = player->GetSession()->GetAccountId();
    std::string factionName = sFactionStore.LookupEntry(factionId)->name[0];

    if (!group)
        return;

    if (player->GetReputationRank(factionId) < REP_NEUTRAL) // don't increase rep unless the player is at least neutral with the faction
        return;

    uint32 curRep = player->GetReputationMgr().GetReputation(factionId);
    uint32 newRep = 0;

    for (GroupReference* itr = group->GetFirstMember(); itr; itr = itr->next())
    {
        Player* member = itr->GetSource();
        if (!member || member->GetSession()->GetAccountId() != accountId)
            continue;

        if (member->GetReputationRank(factionId) < REP_NEUTRAL)
            continue;

        uint32 repAmount = member->GetReputationMgr().GetReputation(factionId);

        if (repAmount > newRep)
            newRep = repAmount;
    }

    ChatHandler(player->GetSession()).PSendSysMessage("Current {} Rep = {} ({})", factionId, curRep, factionName);
    ChatHandler(player->GetSession()).PSendSysMessage("Highest {} Rep = {} ({})", factionId, newRep, factionName);

    if (newRep > curRep)
    {
        uint32 addRep = newRep - curRep;

        player->GetReputationMgr().ModifyReputation(sFactionStore.LookupEntry(factionId), addRep);
        // ChatHandler(player->GetSession()).PSendSysMessage("Reputation with {} increased by {}.", factionName, addRep);
    }
}

void IndividualProgression::UpdateGroupAttunement(Player* player, std::string location)
{
    if (!player || !player->IsInWorld() )
        return;

    if (location.empty())
        return;

    Group* group = player->GetGroup();

    if (!group)
        return;

    if (location == "onyxia40" || location == "onyxia")
    {
        if (player->HasItemCount(ITEM_DRAKEFIRE_AMULET))
        {
            for (GroupReference* itr = group->GetFirstMember(); itr; itr = itr->next())
            {
                Player* member = itr->GetSource();
                if (!member || sIndividualProgression->isBotAccount(member))
                    continue;

                if (member->GetLevel() < 50)
                {
                    ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r needs to be at least level 50.", member->GetName());
                    continue;
                }

                if (!member->HasItemCount(ITEM_DRAKEFIRE_AMULET))
                {
                    if (member->HasItemCount(ITEM_DRAKEFIRE_AMULET, 1, true))
                    {
                        ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r has the Drakefire Amulet in their bank.", member->GetName());
                        continue;
                    }

                    member->AddItem(ITEM_DRAKEFIRE_AMULET, 1);
                    ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r received the Drakefire Amulet.", member->GetName());
                }
            }
            return;
        }
        else
        {
            ChatHandler(player->GetSession()).PSendSysMessage("You must have the Drakefire Amulet in your inventory to use this command.");
            return;
        }
    }
    else if (location == "bt" || location == "blacktemple")
    {
        if (player->HasItemCount(ITEM_MEDALLION_OF_KARABOR) || player->HasItemCount(ITEM_BLESSED_MEDALLION_OF_KARABOR))
        {
            for (GroupReference* itr = group->GetFirstMember(); itr; itr = itr->next())
            {
                Player* member = itr->GetSource();
                if (!member || sIndividualProgression->isBotAccount(member))
                    continue;

                if (member->GetLevel() < 70)
                {
                    ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r needs to be at least level 70.", member->GetName());
                    continue;
                }

                if (isBeforeProgression(member, PROGRESSION_TBC_TIER_2))
                {
                    ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r needs to have progression level 10 (TBC Tier 2).", member->GetName());
                    continue;
                }

                if (!member->HasItemCount(ITEM_MEDALLION_OF_KARABOR) && !member->HasItemCount(ITEM_BLESSED_MEDALLION_OF_KARABOR))
                {
                    if (member->HasItemCount(ITEM_MEDALLION_OF_KARABOR, 1, true) || member->HasItemCount(ITEM_BLESSED_MEDALLION_OF_KARABOR, 1, true))
                    {
                        ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r has the Medallion of Karabor in their bank.", member->GetName());
                        continue;
                    }

                    member->AddItem(ITEM_MEDALLION_OF_KARABOR, 1);
                    ChatHandler(player->GetSession()).PSendSysMessage("|cff00ffff{}|r received the Medallion of Karabor.", member->GetName());
                }
            }
            return;
        }
        else
        {
            ChatHandler(player->GetSession()).PSendSysMessage("You must have the Medallion of Karabor in your inventory to use this command.");
            return;
        }
    }
}

// Grants the attunements of the raids that state has reached, for a bump only. Nothing is taken back when progression goes down.
void IndividualProgression::GrantAttunements(Player* player, ProgressionState state)
{
    if (!enabled || !AutoAttune || !player || !player->IsInWorld() || isBotAccount(player))
        return;

    uint8 stage = state;
    if (progressionLimit && stage > progressionLimit)
        stage = progressionLimit;

    auto giveItem = [player](uint32 itemId, uint32 otherItemId = 0)
    {
        if (player->HasItemCount(itemId, 1, true) || (otherItemId && player->HasItemCount(otherItemId, 1, true)))
            return;

        // An earlier grant may still be waiting in the mailbox
        for (Mail const* mail : player->GetMails())
            for (MailItemInfo const& info : mail->items)
                if (info.item_template == itemId)
                    return;

        ItemPosCountVec dest;
        InventoryResult const result = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, itemId, 1);
        if (result == EQUIP_ERR_OK)
        {
            player->AddItem(itemId, 1);
            return;
        }

        // Only a full bag is mailed: any other refusal, such as the unique check on an item in a trade window, would make a second copy
        if (result != EQUIP_ERR_INVENTORY_FULL)
            return;

        constexpr uint32 NPC_SORIDORMI = 19935;
        Item* item = Item::CreateItem(itemId, 1, player);
        if (!item)
            return;

        CharacterDatabaseTransaction transaction = CharacterDatabase.BeginTransaction();
        MailDraft draft("Raid attunement", "Your bags were full when your progression granted you this attunement. Mail that is not collected is deleted when it expires, 30 days after it was sent.");
        item->SaveToDB(transaction);
        draft.AddItem(item);
        draft.SendMailTo(transaction, MailReceiver(player, player->GetGUID().GetCounter()), MailSender(MAIL_CREATURE, NPC_SORIDORMI));
        CharacterDatabase.CommitTransaction(transaction);
    };

    // Marked as rewarded without the quest's own rewards. A quest in the log leaves it the way an abandon does, slot included, or the next slot walk brings its status back.
    auto giveQuest = [player](uint32 questId)
    {
        QuestStatus const status = player->GetQuestStatus(questId);
        if (status == QUEST_STATUS_REWARDED)
            return;

        if (status != QUEST_STATUS_NONE)
        {
            uint16 const slot = player->FindQuestSlot(questId);
            if (slot < MAX_QUEST_LOG_SIZE)
                player->SetQuestSlot(slot, 0);

            player->TakeQuestSourceItem(questId, false);
            player->AbandonQuest(questId);
            player->RemoveActiveQuest(questId);
        }

        player->SetRewardedQuest(questId);
    };

    if (stage >= PROGRESSION_MOLTEN_CORE)
        giveItem(ITEM_DRAKEFIRE_AMULET);

    if (stage >= PROGRESSION_AQ && !isAttuned(player))
        giveQuest(NAXX40_ATTUNEMENT_1);

    if (stage >= PROGRESSION_TBC_TIER_1)
    {
        giveItem(ITEM_TEMPEST_KEY);
        giveQuest(TRIAL_MAGTHERIDON);
        giveQuest(CUDGEL_OF_KARDESH);
    }

    if (stage >= PROGRESSION_TBC_TIER_2)
    {
        giveQuest(VIALS_OF_ETERNITY);
        giveItem(ITEM_MEDALLION_OF_KARABOR, ITEM_BLESSED_MEDALLION_OF_KARABOR);
    }
}

void IndividualProgression::RemovePlayerAchievement(ObjectGuid::LowType playerGUID, uint32 achievementId)
{
	if (!playerGUID || !achievementId)
        return;

    CharacterDatabase.Execute("DELETE FROM `character_achievement` WHERE `guid` = {} AND `achievement` = {}", playerGUID, achievementId);
}

void IndividualProgression::LoadCustomProgressionEntries(std::string const& customProgressionString)
{
    std::string delimitedValue;
    std::stringstream customProgressionStream;

    customProgressionStream.str(customProgressionString);
    while (std::getline(customProgressionStream, delimitedValue, ','))
    {
        std::string pairOne, pairTwo;
        std::stringstream progressionPairStream(delimitedValue);
        progressionPairStream>>pairOne>>pairTwo;
        uint32 creatureEntryId = atoi(pairOne.c_str());
        uint8 progressionValue = atoi(pairTwo.c_str());
        sIndividualProgression->customProgressionMap[creatureEntryId] = progressionValue;
    }
}

bool IndividualProgression::hasCustomProgressionValue(uint32 creatureEntry)
{
    if (!creatureEntry)
        return false;

    if (customProgressionMap.empty())
        return false;

    return (customProgressionMap.find(creatureEntry) != customProgressionMap.end());
}

bool IndividualProgression::isAttuned(Player* player)
{
    if (!player || !player->IsInWorld())
        return false;

    if ((player->GetQuestStatus(NAXX40_ATTUNEMENT_1) == QUEST_STATUS_REWARDED) || (player->GetQuestStatus(NAXX40_ATTUNEMENT_2) == QUEST_STATUS_REWARDED) || (player->GetQuestStatus(NAXX40_ATTUNEMENT_3) == QUEST_STATUS_REWARDED))
        return true;
    else
        return false;
}

// Past the progression limits of the 40-man Onyxia and Naxxramas: level 80 (AllowVanillaRaidAccess, or progression 18,
// or an excluded account), and progression 18 up to level 70. Level 71-79 never enters. The Drakefire Amulet or the
// Naxxramas attunement is asked of everyone, at any progression.
bool IndividualProgression::isPastOldRaidLimits(Player* player)
{
    return player && ((player->GetLevel() >= 80 && canEnterVanillaRaidAt80(player)) || (player->GetLevel() <= 70 && hasPassedProgression(player, PROGRESSION_WOTLK_TIER_5)));
}

// The config extends level 80 access below progression 18; excluded accounts already have access.
bool IndividualProgression::canEnterVanillaRaidAt80(Player* player)
{
    return AllowVanillaRaidAccess || !isNormalAccount(player) || hasPassedProgression(player, PROGRESSION_WOTLK_TIER_5);
}

void IndividualProgression::LoadAccountRegexes()
{
    auto compile = [](std::string const& option, std::string const& pattern)
        {
            try
            {
                return std::regex(pattern);
            }
            catch (std::regex_error const& e)
            {
                LOG_ERROR("module", "IndividualProgression: {} \"{}\" is not a valid regular expression ({}). No account will match it.", option, pattern, e.what());
                return std::regex();
            }
        };

    std::regex excluded = compile("IndividualProgression.ExcludedAccountsRegex", excludedAccountsRegex);
    std::regex bot = compile("IndividualProgression.BotAccountsRegex", botAccountsRegex);

    std::unique_lock<std::shared_mutex> lock(_accountMatchLock);
    _excludedAccountsRegex = std::move(excluded);
    _botAccountsRegex = std::move(bot);
    _accountMatchCache.clear();
}

IndividualProgression::AccountMatch IndividualProgression::GetAccountMatch(uint32 accountId)
{
    {
        std::shared_lock<std::shared_mutex> lock(_accountMatchLock);
        auto itr = _accountMatchCache.find(accountId);
        if (itr != _accountMatchCache.end())
            return itr->second;
    }

    // AccountMgr::GetName and GetSecurity are blocking login database queries, so they run without the lock held
    std::string accountName;
    if (!AccountMgr::GetName(accountId, accountName))
        return {};

    uint32 const security = AccountMgr::GetSecurity(accountId);

    std::unique_lock<std::shared_mutex> lock(_accountMatchLock);
    AccountMatch match;
    match.excluded = std::regex_match(accountName, _excludedAccountsRegex);
    match.bot = std::regex_match(accountName, _botAccountsRegex);
    match.gm = security >= SEC_GAMEMASTER;
    _accountMatchCache[accountId] = match;
    return match;
}

bool IndividualProgression::isExcludedAccount(Player* player)
{
    if (!player)
        return false;

    return isExcludedAccount(player->GetSession()->GetAccountId());
}

bool IndividualProgression::isExcludedAccount(uint32 accountId)
{
    return GetAccountMatch(accountId).excluded;
}

// By the account and not the session: a bot's session has player security, also on a GM's account.
bool IndividualProgression::isGMAccount(Player* player)
{
    return player && GetAccountMatch(player->GetSession()->GetAccountId()).gm;
}

bool IndividualProgression::isBotAccount(const Player* player)
{
    if (!player)
        return false;

    return isBotAccount(player->GetSession()->GetAccountId());
}

bool IndividualProgression::isBotAccount(uint32 accountId)
{
    return GetAccountMatch(accountId).bot;
}

bool IndividualProgression::isNormalAccount(Player* player)
{
    if (!player)
        return false;

    if (sIndividualProgression->isExcludedAccount(player) || sIndividualProgression->isBotAccount(player))
        return false;

    return true;
}

// The level a bot account stops earning XP at. With BotAccountsFollowGroupCap and a player in the
// bot's group, it is the lowest cap among those players (60 before PROGRESSION_PRE_TBC, 70 before
// PROGRESSION_TBC_TIER_5, the max level after), so a bot never outlevels the tier it plays in.
// Otherwise it is BotAccountsMaxLevel.
uint8 IndividualProgression::GetBotXpCap(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!BotAccountsFollowGroupCap || !group)
        return BotAccountsMaxLevel;

    bool hasPlayer = false;
    uint8 cap = sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL);
    for (GroupReference* itr = group->GetFirstMember(); itr; itr = itr->next())
    {
        Player* member = itr->GetSource();
        if (!member || !member->IsInWorld() || isBotAccount(member))
            continue;

        hasPlayer = true;
        if (isExcludedAccount(member)) // no progression, so no cap
            continue;

        if (!hasPassedProgression(member, PROGRESSION_PRE_TBC))
            cap = std::min<uint8>(cap, 60);
        else if (!hasPassedProgression(member, PROGRESSION_TBC_TIER_5))
            cap = std::min<uint8>(cap, 70);
    }

    return hasPlayer ? cap : BotAccountsMaxLevel;
}

// True for gear from an expansion the character has not reached. The id alone would also lock the
// Death Knight starting gear and heirlooms, which have high ids but a low or no level requirement.
// A character above its cap, such as a GM's, is not locked: it was never held back by progression.
bool IndividualProgression::isLockedExpansionGear(Player* player, ItemTemplate const* proto)
{
    if (!enabled || !LockLaterExpansionGear || !player || !proto || isExcludedAccount(player))
        return false;

    if (proto->Class != ITEM_CLASS_WEAPON && proto->Class != ITEM_CLASS_ARMOR)
        return false;

    uint8 cap;
    if (isBotAccount(player))
        cap = GetBotXpCap(player);
    else if (!hasPassedProgression(player, PROGRESSION_PRE_TBC))
        cap = 60;
    else if (!hasPassedProgression(player, PROGRESSION_TBC_TIER_5))
        cap = 70;
    else
        return false;

    if (player->GetLevel() > cap)
        return false;

    if (cap <= 60)
    {
        // The Blood Elf and Draenei versions of the vanilla rank gear, sold by the vanilla vendors.
        if (proto->ItemId >= 29594 && proto->ItemId <= 29617)
            return false;

        return proto->ItemId >= 23728 && (proto->RequiredLevel >= 57 || proto->ItemLevel > 92);
    }

    if (cap <= 70)
    {
        // TBC gear with WotLK ids: Sunwell jewelcrafting, a Sunwell drop and the last arena and honor rewards.
        switch (proto->ItemId)
        {
            case 35693:
            case 35694:
            case 35700:
            case 35702:
            case 35703:
            case 35733:
            case 36737:
            case 37739:
            case 37740:
            case 37927:
            case 37928:
            case 37929:
                return false;
        }

        return proto->ItemId >= 35570 && (proto->RequiredLevel >= 67 || proto->ItemLevel > 164);
    }

    return false;
}

bool IndividualProgression::isPlayerInDungeonOrRaid(Player* player)
{
    if (!player || !player->IsInWorld())
        return false;

    Map const* map = player->GetMap();
    return (map && (map->IsDungeon() || map->IsRaid()));
}

void IndividualProgression::SyncBotsProgressionToLeader(Group* group)
{
    if (!group)
        return;

    ObjectGuid leaderGuid = group->GetLeaderGUID();
    if (!leaderGuid)
        return;

    Player* leader = ObjectAccessor::FindPlayer(leaderGuid);
    if (!leader || !isNormalAccount(leader))
        return;

    uint8 refProgress = GetPlayerProgressionFromQuests(leader);

    if (!refProgress)
        return;

    for (GroupReference* itr = group->GetFirstMember(); itr; itr = itr->next())
    {
        Player* member = itr->GetSource();
        if (!member || isNormalAccount(member))
            continue;

        ForceUpdateProgressionState(member, static_cast<ProgressionState>(refProgress));
    }
}

void IndividualProgression::checkIPPhasing(Player* player, uint32 newArea)
{
    if (!player || !player->IsInWorld())
        return;

    player->RemoveAura(IPP_PHASE);
    player->RemoveAura(IPP_PHASE_II);
    player->RemoveAura(IPP_PHASE_III);
    player->RemoveAura(IPP_PHASE_IV);
    player->RemoveAura(IPP_PHASE_V);
    player->RemoveAura(IPP_PHASE_VI);

    switch (newArea) {
        case AREA_DARKSHORE:
        case AREA_GROVE_OF_THE_ANCIENTS:
        case AREA_WILDBEND_RIVER:
        case AREA_TWILIGHT_VALE:
        case AREA_SCARAB_WALL:
        case AREA_SCARAB_DAIS:
            if (hasPassedProgression(player, PROGRESSION_PRE_AQ) && isBeforeProgression(player, PROGRESSION_AQ_WAR))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_SILITHUS:
            if (hasPassedProgression(player, PROGRESSION_PRE_AQ) && isBeforeProgression(player, PROGRESSION_AQ_WAR))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_AQ_WAR))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_HIVE_ASHI:
        case AREA_HIVE_ZORA:
        case AREA_HIVE_REGAL:
            if (hasPassedProgression(player, PROGRESSION_PRE_AQ) && isBeforeProgression(player, PROGRESSION_AQ_WAR))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_AQ_WAR))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_BOUGH_SHADOW:
        case AREA_SERADANE:
        case AREA_DREAM_BOUGH:
        case AREA_JADEMIR_LAKE:
        case AREA_TWILIGHT_GROVE:
            if (hasPassedProgression(player, PROGRESSION_ONYXIA))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_SILVERMOON_CITY:
            if (isBeforeProgression(player, PROGRESSION_TBC_TIER_4))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_DUROTAR:
        case AREA_ROCKTUSK_FARM:
        case AREA_TIRISFAL_GLADES:
        case AREA_RUINS_OF_LORDAERON_B:
        case AREA_MULGORE:
        case AREA_VALLEY_OF_HEROES:
        case AREA_ELWYNN_FOREST:
        case AREA_DUN_MOROGH:
        case AREA_TELDRASSIL:
        case AREA_EASTERN_PLAGUELANDS:
        case AREA_PESTILENT_SCAR:
        case AREA_THE_MARRIS_STEAD:
        case AREA_CORINS_CROSSING:
        case AREA_BLASTED_LANDS:
        case AREA_RISE_OF_THE_DEFILER:
        case AREA_DREADMAUL_HOLD:
        case AREA_DREADMAUL_POST:
        case AREA_SERPENTS_COIL:
        case AREA_TANARIS:
        case AREA_GADGETZAN:
        case AREA_ABYSSAL_SANDS:
        case AREA_BROKEN_PILLAR:
        case AREA_WINTERSPRING:
        case AREA_TIMBERMAW_POST:
        case AREA_FROSTSABER_ROCK:
        case AREA_ICE_THISTLE_HILLS:
        case AREA_MAZTHORIL:
        case AREA_AZSHARA:
        case AREA_HALDARR_ENCAMPMENT:
        case AREA_THE_SHATTERED_STRAND:
        case AREA_SOUTHRIDGE_BEACH:
        case AREA_BURNING_STEPPES:
        case AREA_DRACO_DAR:
        case AREA_BLACKROCK_MOUNTAIN:
        case AREA_DREADMAUL_ROCK:
        case AREA_RUINS_OF_THAURISSAN:
            if (hasPassedProgression(player, PROGRESSION_AQ) && isBeforeProgression(player, PROGRESSION_NAXX40))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_ARGENT_TOURNAMENT_GROUNDS:
        case AREA_ARGENT_SUNREAVER_PAVILION:
        case AREA_ARGENT_SILVER_COVENANT_PAVILION:
        case AREA_THE_RING_OF_CHAMPIONS:
        case AREA_THE_ASPIRANTS_RING:
        case AREA_THE_ARGENT_VALIANTS_RING:
        case AREA_THE_ALLIANCE_VALIANTS_RING:
        case AREA_THE_HORDE_VALIANTS_RING:
        case AREA_ARGENT_PAVILION:
            if (hasPassedProgression(player, PROGRESSION_WOTLK_TIER_2))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_SUNWELL_PLATEAU:
        case AREA_SUNWELL_PLATEAU_B:
        case AREA_ISLE_OF_QUEL_DANAS:
        case AREA_MAGISTERS_TERRACE:
        case AREA_SHATTERED_SUN_STAGING:
        case AREA_SILVERMOONS_PRIDE:
        case AREA_SUNS_REACH_SANCTUM:
        case AREA_SUNS_REACH_HARBOR:
        case AREA_SUNS_REACH_ARMORY:
        case AREA_DAWNSTAR_VILLAGE:
        case AREA_THE_DAWNING_SQUARE:
            if (!isBotAccount(player))
                player->RemoveAura(SONG_OF_VICTORY);

            if (isBotAccount(player) || player->GetReputationRank(FACTION_SHATTERED_SUN) >= REP_REVERED)
            {
                player->CastSpell(player, IPP_PHASE_II, false);
                player->CastSpell(player, IPP_PHASE_III, false);
                player->CastSpell(player, IPP_PHASE_IV, false);

                if (!isBotAccount(player))
                {
                    if (player->GetQuestStatus(QUEST_SANCTUM_WARDS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_DISCOVERING_ROOTS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_ERRATIC_BEHAVIOR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_MISSING_MAGISTRIX) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_DISTRACTION_DEAD_SCAR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_MAKING_READY) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_BATTLE_FOR_ARMORY) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_TAKING_THE_HARBOR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_INTERCEPT_REINFORCEMENTS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_ATAMAL_ARMAMENTS) == QUEST_STATUS_REWARDED)
                    {
                        player->AddAura(SONG_OF_VICTORY, player);
                    }
                }
            }
            else if (player->GetReputationRank(FACTION_SHATTERED_SUN) >= REP_HONORED)
            {
                player->CastSpell(player, IPP_PHASE_II, false);
                player->CastSpell(player, IPP_PHASE_III, false);
                player->CastSpell(player, IPP_PHASE_VI, false);
            }
            else if (player->GetReputationRank(FACTION_SHATTERED_SUN) >= REP_FRIENDLY)
            {
                player->CastSpell(player, IPP_PHASE_II, false);
                player->CastSpell(player, IPP_PHASE_V, false);
                player->CastSpell(player, IPP_PHASE_VI, false);
            }
            else // if (player->GetReputationRank(FACTION_SHATTERED_SUN) < REP_FRIENDLY)
            {
                player->CastSpell(player, IPP_PHASE, false);
                player->CastSpell(player, IPP_PHASE_V, false);
                player->CastSpell(player, IPP_PHASE_VI, false);
            }
            break;		
        case AREA_THE_DARK_PORTAL:
            if (hasPassedProgression(player, PROGRESSION_AQ) && isBeforeProgression(player, PROGRESSION_NAXX40))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_NAXX40) && isBeforeProgression(player, PROGRESSION_PRE_TBC))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_PURGATION_ISLE:
            if (isBeforeProgression(player, PROGRESSION_AQ))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_AQ))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_DEADWIND_PASS:
        case AREA_DEADWIND_RAVINE:
        case AREA_DIAMONDHEAD_RIVER:
        case AREA_ARIDENS_CAMP:
        case AREA_THE_VICE:
        case AREA_KARAZHAN:
        case AREA_MORGANS_PLOT:
        case AREA_DEADMANS_CROSSING:
        case AREA_THE_MASTERS_CELLAR:
        case AREA_GROSHGOK_COMPOUND:
        case AREA_SLEEPING_GORGE:
            if (isBeforeProgression(player, PROGRESSION_PRE_TBC))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_IRONTREE_WOOD:
            if (player->getClass() == CLASS_HUNTER && ((player->GetQuestStatus(QUEST_THE_ANCIENT_LEAF) == QUEST_STATUS_INCOMPLETE) || (player->GetQuestStatus(QUEST_THE_ANCIENT_LEAF) == QUEST_STATUS_REWARDED)))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_SHATTRATH_CITY:
            if (hasPassedProgression(player, PROGRESSION_TBC_TIER_4))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            if (player->GetQuestStatus(QUEST_MANA_CELLS) == QUEST_STATUS_REWARDED)
            {
                player->CastSpell(player, IPP_PHASE_III, false);
            }
            break;
        case AREA_THRONE_OF_KILJAEDEN:
            if (isBeforeProgression(player, PROGRESSION_TBC_TIER_4))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_TBC_TIER_4))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        case AREA_FOREST_SONG:
            if (hasPassedProgression(player, PROGRESSION_PRE_TBC))
            {
                player->CastSpell(player, IPP_PHASE, false);
            }
            break;
        case AREA_STORMWIND_CITY:
            if (!hasPassedProgression(player, PROGRESSION_PRE_TBC))
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            else if (hasPassedProgression(player, PROGRESSION_TBC_TIER_5))
            {
                player->CastSpell(player, IPP_PHASE_III, false);
            }
            break;
        case AREA_ORGRIMMAR:
            if (hasPassedProgression(player, PROGRESSION_TBC_TIER_5))
            {
                player->CastSpell(player, IPP_PHASE_III, false);
            }
            break;
        case AREA_UNDERCITY:
            if ((player->GetQuestStatus(BATTLE_UNDERCITY_HORDE) == QUEST_STATUS_REWARDED) || (player->GetQuestStatus(BATTLE_UNDERCITY_ALLIANCE) == QUEST_STATUS_REWARDED))
            {
                player->CastSpell(player, IPP_PHASE_III, false);
            }
            else
            {
                player->CastSpell(player, IPP_PHASE_II, false);
            }
            break;
        default:

            uint32 mapid = player->GetMapId();

            if (mapid == MAP_VAULT_OF_ARCHAVON)
            {
                if (hasPassedProgression(player, PROGRESSION_WOTLK_TIER_1) && isBeforeProgression(player, PROGRESSION_WOTLK_TIER_2))
                {
                    player->CastSpell(player, IPP_PHASE, false);
                    break;
                }
                else if (hasPassedProgression(player, PROGRESSION_WOTLK_TIER_2) && isBeforeProgression(player, PROGRESSION_WOTLK_TIER_3))
                {
                    player->CastSpell(player, IPP_PHASE, false);
                    player->CastSpell(player, IPP_PHASE_II, false);
                    break;
                }
                else if (hasPassedProgression(player, PROGRESSION_WOTLK_TIER_3))
                {
                    player->CastSpell(player, IPP_PHASE, false);
                    player->CastSpell(player, IPP_PHASE_II, false);
                    player->CastSpell(player, IPP_PHASE_III, false);
                    break;
                }
            }
            if (mapid == MAP_MAGISTERS_TERRACE || mapid == MAP_THE_SUNWELL)
            {
                if (!isBotAccount(player))
                {
                    player->RemoveAura(SONG_OF_VICTORY);

                    if (player->GetQuestStatus(QUEST_SANCTUM_WARDS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_DISCOVERING_ROOTS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_ERRATIC_BEHAVIOR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_MISSING_MAGISTRIX) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_DISTRACTION_DEAD_SCAR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_MAKING_READY) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_BATTLE_FOR_ARMORY) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_TAKING_THE_HARBOR) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_INTERCEPT_REINFORCEMENTS) == QUEST_STATUS_REWARDED &&
                        player->GetQuestStatus(QUEST_ATAMAL_ARMAMENTS) == QUEST_STATUS_REWARDED)
                    {
                        player->AddAura(SONG_OF_VICTORY, player);
                    }
                }
            }
            if ((mapid == MAP_SHADOWFANG_KEEP) ||
                (mapid == MAP_RAZORFEN_DOWNS)  ||
                (mapid == MAP_SCARLET_MONASTERY) ||
                (mapid == MAP_SCHOLOMANCE) ||
                (mapid == MAP_STRATHOLME) ||
                (mapid == MAP_DIRE_MAUL))
            {
                if (earlyScourgeBosses || (hasPassedProgression(player, PROGRESSION_AQ) && isBeforeProgression(player, PROGRESSION_NAXX40)))
                {
                    player->CastSpell(player, IPP_PHASE, false);
                    break;
                }
            }
    }
}

void IndividualProgression::checkIPProgression(Player* killer)
{
    if (!enabled || disableDefaultProgression)
        return;

    if (!killer || !killer->IsInWorld())
        return;

    uint8 currentState = GetPlayerProgressionFromQuests(killer);

    static const std::vector<std::pair<uint16, ProgressionState>> achievementMap =
    {
        { HALION_KILL,        PROGRESSION_WOTLK_TIER_5   },
        { LICH_KING_KILL,     PROGRESSION_WOTLK_TIER_4   },
        { ANUB_ARAK_KILL,     PROGRESSION_WOTLK_TIER_3   },
        { KEL_THUZAD_KILL,    PROGRESSION_WOTLK_TIER_1   },
        { KIL_JAEDEN_KILL,    PROGRESSION_TBC_TIER_5     },
//      { ZUL_JIN_KILL,       PROGRESSION_TBC_TIER_4     },
        { ILLIDAN_KILL,       PROGRESSION_TBC_TIER_4     },
        { KAEL_THAS_KILL,     PROGRESSION_TBC_TIER_2     },
        { MALCHEZAAR_KILL,    PROGRESSION_TBC_TIER_1     },
        { KEL_THUZAD_40_KILL, PROGRESSION_NAXX40         },
        { C_THUN_KILL,        PROGRESSION_AQ             },
        { NEFARIAN_KILL,      PROGRESSION_BLACKWING_LAIR },
        { ONYXIA_KILL,        PROGRESSION_ONYXIA         },
        { RAGNAROS_KILL,      PROGRESSION_MOLTEN_CORE    }
    };

    for (auto const& [achievementId, progState] : achievementMap)
    {
        if (killer->HasAchieved(achievementId))
        {
            if (currentState < progState)
                UpdateProgressionState(killer, progState);
            return;
        }
    }
}

bool IndividualProgression::checkCustomKillProgression(Player* killer, Creature* killed)
{
    if (!enabled)
        return false;

    if (!killed || !killer || !killer->IsInWorld())
        return false;

    uint32 entry = killed->GetEntry();

    if (hasCustomProgressionValue(entry))
    {
        UpdateProgressionState(killer, static_cast<ProgressionState>(customProgressionMap[entry]));
        return true;
    }

    return false;
}

void IndividualProgression::checkKillProgression(Player* killer, Creature* killed)
{
    if (!enabled)
        return;

    if (!killed || !killer || !killer->IsInWorld())
        return;

    uint32 entry = killed->GetEntry();

    /*
    if (hasCustomProgressionValue(entry))
    {
        UpdateProgressionState(killer, static_cast<ProgressionState>(customProgressionMap[entry]));
        return;
    }

    if (disableDefaultProgression)
        return;
    */

    static const std::unordered_map<uint32, ProgressionState> bossMap =
    {
        { RAGNAROS,     PROGRESSION_MOLTEN_CORE    },
        { ONYXIA_40,    PROGRESSION_ONYXIA         },
        { NEFARIAN,     PROGRESSION_BLACKWING_LAIR },
        { CTHUN,        PROGRESSION_AQ             },
        { KELTHUZAD_40, PROGRESSION_NAXX40         },
        { MALCHEZAAR,   PROGRESSION_TBC_TIER_1     },
        { KAELTHAS,     PROGRESSION_TBC_TIER_2     },
        { ILLIDAN,      PROGRESSION_TBC_TIER_4     },
//      { ZULJIN,       PROGRESSION_TBC_TIER_4     },
        { KILJAEDEN,    PROGRESSION_TBC_TIER_5     },
        { KELTHUZAD,    PROGRESSION_WOTLK_TIER_1   },
        { YOGGSARON,    PROGRESSION_WOTLK_TIER_2   },
        { ANUBARAK,     PROGRESSION_WOTLK_TIER_3   },
        { LICH_KING,    PROGRESSION_WOTLK_TIER_4   },
        { HALION,       PROGRESSION_WOTLK_TIER_5   }
    };

    auto bossKill = bossMap.find(entry);
    if (bossKill != bossMap.end())
    {
        ProgressionState prog = bossKill->second;
        if (!progressionLimit || (progressionLimit >= prog))
            UpdateProgressionState(killer, prog);

        if (entry == KELTHUZAD_40)
            UpdateProgressionAchievements(killer, KEL_THUZAD_40_KILL);
    }
}

void IndividualProgression::UpdateProgressionAchievements(Player* player, uint16 achievementID)
{
    if (!achievementID || !player || !player->IsInWorld())
        return;

    AchievementEntry const* entry = sAchievementStore.LookupEntry(achievementID);
    if (!entry)
        return;

    player->CompletedAchievement(entry);
}

uint32 IndividualProgression::GetVanillaPvpKillRequirement(uint8 rank) const
{
    uint32 const killRequirements[IPP_PVP_RANK_COUNT] =
    {
        VanillaPvpKillRank1,  VanillaPvpKillRank2,  VanillaPvpKillRank3,  VanillaPvpKillRank4,
        VanillaPvpKillRank5,  VanillaPvpKillRank6,  VanillaPvpKillRank7,  VanillaPvpKillRank8,
        VanillaPvpKillRank9,  VanillaPvpKillRank10, VanillaPvpKillRank11, VanillaPvpKillRank12,
        VanillaPvpKillRank13, VanillaPvpKillRank14
    };

    return rank < IPP_PVP_RANK_COUNT ? killRequirements[rank] : 0;
}

// Highest rank the player's lifetime honorable kills entitle them to, or -1 for no rank at all.
int8 IndividualProgression::GetEarnedVanillaPvpRank(Player* player) const
{
    if (!player || !player->IsInWorld())
        return -1;

    uint32 kills = player->GetUInt32Value(PLAYER_FIELD_LIFETIME_HONORABLE_KILLS);

    for (int8 rank = int8(IPP_PVP_RANK_COUNT) - 1; rank >= 0; --rank)
        if (kills >= GetVanillaPvpKillRequirement(rank))
            return rank;

    return -1;
}

// Highest rank the hidden rank quests say the player has actually been granted, or -1 for none.
int8 IndividualProgression::GetRecordedVanillaPvpRank(Player* player) const
{
    if (!player || !player->IsInWorld())
        return -1;

    for (int8 rank = int8(IPP_PVP_RANK_COUNT) - 1; rank >= 0; --rank)
        if (player->GetQuestStatus(IPP_PVP_QUEST_BASE + rank + 1) == QUEST_STATUS_REWARDED)
            return rank;

    return -1;
}

// New ranks stop being earned at the Dark Portal unless the config extends it past Vanilla.
bool IndividualProgression::CanEarnVanillaPvpRank(Player* player) const
{
    return VanillaPvpTitlesEarnPostVanilla || isBeforeProgression(player, PROGRESSION_PRE_TBC);
}

// The character's own rank, which the rank quests, ranked gear and the lifetime rank byte follow, or -1 for none.
int8 IndividualProgression::GetHeldVanillaPvpRank(Player* player) const
{
    int8 recordedRank = GetRecordedVanillaPvpRank(player);
    int8 earnedRank = GetEarnedVanillaPvpRank(player);

    // Characters from before the rank quests have no record, so their kills stand in.
    // Ranks Award is about to record count already, as the achievement hook runs while it is still recording.
    if (recordedRank < 0 || (earnedRank > recordedRank && CanEarnVanillaPvpRank(player)))
        recordedRank = earnedRank;

    return VanillaPvpKeepRankOnRaise ? recordedRank : std::min(recordedRank, earnedRank);
}

// Highest rank whose achievement the character has, which may come from another character on the account, or -1.
int8 IndividualProgression::GetAchievedVanillaPvpRank(Player* player) const
{
    if (!VanillaPvpTitleFromAchievement || !player || !player->IsInWorld())
        return -1;

    if (!VanillaPvpTitlesKeepPostVanilla && hasPassedProgression(player, PROGRESSION_PRE_TBC))
        return -1;

    TeamId teamId = player->GetTeamId(true);
    if (teamId != TEAM_ALLIANCE && teamId != TEAM_HORDE)
        return -1;

    for (int8 rank = int8(IPP_PVP_RANK_COUNT) - 1; rank >= 0; --rank)
        if (player->HasAchieved(AchievementData[rank].AchievementId[teamId]))
            return rank;

    return -1;
}

// Removes the rank titles and rank quests the character is not entitled to.
void IndividualProgression::CleanUpVanillaPvpTitles(Player* player)
{
    if (!player || !player->IsInWorld())
        return;

    TeamId teamId = player->GetTeamId(true);

    if (teamId != TEAM_ALLIANCE && teamId != TEAM_HORDE)
        return;

    // Ranks are given up entirely once the player leaves Vanilla, unless configured to persist.
    bool dropAllRanks = !VanillaPvpTitlesKeepPostVanilla && hasPassedProgression(player, PROGRESSION_PRE_TBC);

    int8 heldRank = dropAllRanks ? -1 : GetHeldVanillaPvpRank(player);
    int8 titleRank = std::max(heldRank, GetAchievedVanillaPvpRank(player));

    // Vanilla gave a player the title of their current rank and nothing else,
    // which matters because killing a high ranked player paid more honor and a Grand Marshal had no way to hide behind a Private title.
    // Ranks below the current one are taken away unless the server opts out with VanillaPvpKeepAllEarnedTitles.
    for (int8 rank = 0; rank < int8(IPP_PVP_RANK_COUNT); ++rank)
    {
        if (rank == titleRank || (VanillaPvpKeepAllEarnedTitles && rank < titleRank))
            continue;

        CharTitlesEntry const* titleEntry = sCharTitlesStore.LookupEntry(TitleData[rank].TitleId[teamId]);

        if (titleEntry && player->HasTitle(titleEntry))
            player->SetTitle(titleEntry, true);
    }

    // Keep the hidden rank quests in step with the ranks the player still holds.
    for (int8 rank = int8(IPP_PVP_RANK_COUNT) - 1; rank > heldRank; --rank)
    {
        uint32 questId = IPP_PVP_QUEST_BASE + rank + 1;

        if (player->GetQuestStatus(questId) == QUEST_STATUS_REWARDED)
            player->RemoveRewardedQuest(questId);
    }
}

void IndividualProgression::AwardEarnedVanillaPvpTitles(Player* player)
{
    if (!player || !player->IsInWorld())
        return;

    TeamId teamId = player->GetTeamId(true);
    if (teamId != TEAM_ALLIANCE && teamId != TEAM_HORDE)
        return;

    int8 heldRank = CanEarnVanillaPvpRank(player) ? GetHeldVanillaPvpRank(player) : -1;
    CharTitlesEntry const* heldTitle = heldRank < 0 ? nullptr : sCharTitlesStore.LookupEntry(TitleData[heldRank].TitleId[teamId]);

    if (heldTitle)
    {
        // Record every rank the player has reached in its hidden quest so the `conditions` table can gate ranked gear on it.
        // SetTitle does nothing when the title is already known, so this settles after the first pass instead of churning on every zone change.
        for (int8 rank = 0; rank <= heldRank; ++rank)
        {
            // A rank whose achievement is missing has its title granted for this pass,
            // because ACHIEVEMENT_CRITERIA_TYPE_OWN_RANK is credited off a known title.
            // CleanUpVanillaPvpTitles takes it back straight after, and once the achievement is there the grant stops happening.
            if (!player->HasAchieved(AchievementData[rank].AchievementId[teamId]))
            {
                if (CharTitlesEntry const* titleEntry = sCharTitlesStore.LookupEntry(TitleData[rank].TitleId[teamId]))
                    player->SetTitle(titleEntry);
            }

            uint32 questId = IPP_PVP_QUEST_BASE + rank + 1;

            if (player->GetQuestStatus(questId) != QUEST_STATUS_REWARDED)
            {
                if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId))
                {
                    player->AddQuest(quest, nullptr);
                    player->CompleteQuest(questId);
                    player->RewardQuest(quest, 0, player, false, false);
                }
            }
        }

        // The core credits each rank achievement from ACHIEVEMENT_CRITERIA_TYPE_OWN_RANK, but only fires that when a title actually changes.
        // Ask for it directly so a player whose title is already in place, yet lost the achievement to the old cleanup code, gets it credited back.
        player->UpdateAchievementCriteria(ACHIEVEMENT_CRITERIA_TYPE_OWN_RANK);

        constexpr uint32 ALLIANCE_PVP_RANK_OFFSET = 4; // rank 1-4 are not used, need to add 4 to align with rank 1 = title ID 5
        constexpr uint32 HORDE_PVP_RANK_OFFSET = 10;   // horde titles start at ID 15, need to subtract 10 to align with rank 1 = title ID 5

        uint32 lifetimeRank = teamId == TEAM_ALLIANCE
            ? heldTitle->ID + ALLIANCE_PVP_RANK_OFFSET
            : heldTitle->ID - HORDE_PVP_RANK_OFFSET;

        player->SetByteValue(PLAYER_FIELD_BYTES, PLAYER_FIELD_BYTES_OFFSET_LIFETIME_MAX_PVP_RANK, uint8(lifetimeRank));
    }

    ShowVanillaPvpTitle(player);
}

// Gives the title the character is to show. CleanUpVanillaPvpTitles takes the others, so it has to run after this.
void IndividualProgression::ShowVanillaPvpTitle(Player* player)
{
    if (!player || !player->IsInWorld())
        return;

    TeamId teamId = player->GetTeamId(true);
    if (teamId != TEAM_ALLIANCE && teamId != TEAM_HORDE)
        return;

    bool canEarn = CanEarnVanillaPvpRank(player);
    int8 achievedRank = GetAchievedVanillaPvpRank(player);

    // Once ranks stop being earned, only a title shared by the account is still handed out or selected.
    if (!canEarn && achievedRank < 0)
        return;

    int8 titleRank = std::max(GetHeldVanillaPvpRank(player), achievedRank);
    if (titleRank < 0)
        return;

    CharTitlesEntry const* highestTitle = sCharTitlesStore.LookupEntry(TitleData[titleRank].TitleId[teamId]);
    if (!highestTitle)
        return;

    // Vanilla showed the current rank and nothing else, so that is the only title handed out unless the server keeps all of them.
    for (int8 rank = VanillaPvpKeepAllEarnedTitles ? 0 : titleRank; rank <= titleRank; ++rank)
    {
        if (!canEarn && rank > achievedRank)
            break;

        if (CharTitlesEntry const* titleEntry = sCharTitlesStore.LookupEntry(TitleData[rank].TitleId[teamId]))
            player->SetTitle(titleEntry);
    }

    uint32 chosenTitleId = player->GetUInt32Value(PLAYER_CHOSEN_TITLE);
    bool chosenIsPvpRank = chosenTitleId != 0 && chosenTitleId < 29; // PvP Titles go from 1 to 28.

    // A player showing a rank title is moved to their title rank, since that is the only rank title they keep.
    // With VanillaPvpKeepAllEarnedTitles on, a lower rank they picked themselves has to stick,
    // and they are only moved when the rank they had picked is one they no longer hold.
    // Bots never pick for themselves, so they always show their title rank. A non-PvP title is left alone either way.
    if (player->HasTitle(highestTitle)
        && (isBotAccount(player) || (chosenIsPvpRank && (!VanillaPvpKeepAllEarnedTitles || !player->HasTitle(chosenTitleId)))))
        player->SetCurrentTitle(highestTitle);
}

class IndividualPlayerProgression_WorldScript : public WorldScript
{
private:
    static void LoadConfig()
    {
        sIndividualProgression->customProgressionMap.clear();
        sIndividualProgression->enabled = sConfigMgr->GetOption<bool>("IndividualProgression.Enable", true);
        sIndividualProgression->vanillaPowerAdjustment = sConfigMgr->GetOption<float>("IndividualProgression.VanillaPowerAdjustment", 1);
        sIndividualProgression->vanillaHealingAdjustment = sConfigMgr->GetOption<float>("IndividualProgression.VanillaHealingAdjustment", 1);
        sIndividualProgression->tbcPowerAdjustment = sConfigMgr->GetOption<float>("IndividualProgression.TBCPowerAdjustment", 1);
        sIndividualProgression->tbcHealingAdjustment = sConfigMgr->GetOption<float>("IndividualProgression.TBCHealingAdjustment", 1);
        sIndividualProgression->questXpFix = sConfigMgr->GetOption<bool>("IndividualProgression.QuestXPFix", true);
        sIndividualProgression->requireNaxxStrath = sConfigMgr->GetOption<bool>("IndividualProgression.RequireNaxxStrathEntrance", false);
        sIndividualProgression->doableNaxx40Bosses_4H = sConfigMgr->GetOption<bool>("IndividualProgression.doableNaxx40Bosses_4H", false);
        sIndividualProgression->doableNaxx40Bosses_Gluth = sConfigMgr->GetOption<bool>("IndividualProgression.doableNaxx40Bosses_Gluth", false);
        sIndividualProgression->doableNaxx40Bosses_Patchwerk = sConfigMgr->GetOption<bool>("IndividualProgression.doableNaxx40Bosses_Patchwerk", false);
        sIndividualProgression->doableNaxx40Bosses_Razuvious = sConfigMgr->GetOption<bool>("IndividualProgression.doableNaxx40Bosses_Razuvious", false);
        sIndividualProgression->enforceGroupRules = sConfigMgr->GetOption<bool>("IndividualProgression.EnforceGroupRules", false);
        sIndividualProgression->fishingFix = sConfigMgr->GetOption<bool>("IndividualProgression.FishingFix", true);
        sIndividualProgression->VanillaHunterPets = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaHunterPets", true);
        sIndividualProgression->WarlockDemonTrainers = sConfigMgr->GetOption<bool>("IndividualProgression.WarlockDemonTrainers", true);
        sIndividualProgression->VanillaProfessions = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaProfessions", true);
        sIndividualProgression->simpleConfigOverride = sConfigMgr->GetOption<bool>("IndividualProgression.SimpleConfigOverride", true);
        sIndividualProgression->progressionLimit = sConfigMgr->GetOption<uint8>("IndividualProgression.ProgressionLimit", 0);
        sIndividualProgression->startingProgression = sConfigMgr->GetOption<uint8>("IndividualProgression.StartingProgression", 0);
        sIndividualProgression->questMoneyAtLevelCap = sConfigMgr->GetOption<bool>("IndividualProgression.QuestMoneyAtLevelCap", true);
        sIndividualProgression->repeatableVanillaQuestsXp = sConfigMgr->GetOption<bool>("IndividualProgression.RepeatableVanillaQuestsXP", true);
        sIndividualProgression->disableDefaultProgression = sConfigMgr->GetOption<bool>("IndividualProgression.DisableDefaultProgression", false);
        sIndividualProgression->tbcRacesProgressionLevel = sConfigMgr->GetOption<uint8>("IndividualProgression.TbcRacesUnlockProgression", 0);
        sIndividualProgression->tbcRacesStartingProgression = sConfigMgr->GetOption<uint8>("IndividualProgression.tbcRacesStartingProgression", 0);
        sIndividualProgression->deathKnightProgressionLevel = sConfigMgr->GetOption<uint8>("IndividualProgression.DeathKnightUnlockProgression", 13);
        sIndividualProgression->deathKnightStartingProgression = sConfigMgr->GetOption<uint8>("IndividualProgression.DeathKnightStartingProgression", 13);
        sIndividualProgression->RequiredZulGurubProgression = sConfigMgr->GetOption<uint8>("IndividualProgression.RequiredZulGurubProgression", 3);
        sIndividualProgression->RequiredZulAmanProgression = sConfigMgr->GetOption<uint8>("IndividualProgression.RequiredZulAmanProgression", 12);
        sIndividualProgression->LoadCustomProgressionEntries(sConfigMgr->GetOption<std::string>("IndividualProgression.CustomProgression", ""));
        sIndividualProgression->earlyDungeonSet2 = sConfigMgr->GetOption<bool>("IndividualProgression.AllowEarlyDungeonSet2", false);
        sIndividualProgression->earlyScourgeBosses = sConfigMgr->GetOption<bool>("IndividualProgression.AllowEarlyScourgeBosses", false);
        sIndividualProgression->tbcArenaSeason = sConfigMgr->GetOption<uint8>("IndividualProgression.TBC.ArenaSeason", 1);
        sIndividualProgression->wotlkArenaSeason = sConfigMgr->GetOption<uint8>("IndividualProgression.WotLK.ArenaSeason", 5);
        sIndividualProgression->VanillaPvpKillRank1 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank1", 100);
        sIndividualProgression->VanillaPvpKillRank2 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank2", 200);
        sIndividualProgression->VanillaPvpKillRank3 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank3", 400);
        sIndividualProgression->VanillaPvpKillRank4 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank4", 800);
        sIndividualProgression->VanillaPvpKillRank5 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank5", 1400);
        sIndividualProgression->VanillaPvpKillRank6 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank6", 2000);
        sIndividualProgression->VanillaPvpKillRank7 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank7", 3000);
        sIndividualProgression->VanillaPvpKillRank8 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank8", 4500);
        sIndividualProgression->VanillaPvpKillRank9 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank9", 6000);
        sIndividualProgression->VanillaPvpKillRank10 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank10", 8000);
        sIndividualProgression->VanillaPvpKillRank11 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank11", 10000);
        sIndividualProgression->VanillaPvpKillRank12 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank12", 13000);
        sIndividualProgression->VanillaPvpKillRank13 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank13", 18000);
        sIndividualProgression->VanillaPvpKillRank14 = sConfigMgr->GetOption<uint32>("IndividualProgression.VanillaPvpKillRequirement.Rank14", 24000);
        sIndividualProgression->VanillaPvpTitlesKeepPostVanilla = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaPvpTitlesPersistAfterVanilla", true);
        sIndividualProgression->VanillaPvpTitlesEarnPostVanilla = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaPvpEarnTitlesAfterVanilla", false);
        sIndividualProgression->VanillaPvpKeepAllEarnedTitles = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaPvpKeepAllEarnedTitles", false);
        sIndividualProgression->VanillaPvpKeepRankOnRaise = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaPvpKeepRankOnRaise", true);
        sIndividualProgression->VanillaPvpTitleFromAchievement = sConfigMgr->GetOption<bool>("IndividualProgression.VanillaPvpTitleFromAchievement", true);
        sIndividualProgression->BotAccountsEarnPvPTitles = sConfigMgr->GetOption<bool>("IndividualProgression.BotAccountsEarnPvPTitles", false);
        sIndividualProgression->DisableRDF = sConfigMgr->GetOption<bool>("IndividualProgression.DisableRDF", false);
        sIndividualProgression->DisableQuestMarkers = sConfigMgr->GetOption<bool>("IndividualProgression.DisableQuestMarkers", true);
        sIndividualProgression->MaxMonsterSight = sConfigMgr->GetOption<bool>("IndividualProgression.MaxMonsterSight", true);
        sIndividualProgression->BotOnlyAdjustments = sConfigMgr->GetOption<bool>("IndividualProgression.BotOnlyAdjustments", false);
        sIndividualProgression->excludedAccountsRegex = sConfigMgr->GetOption<std::string>("IndividualProgression.ExcludedAccountsRegex", "");
        sIndividualProgression->botAccountsRegex = sConfigMgr->GetOption<std::string>("IndividualProgression.BotAccountsRegex", "^RNDBOT.*");
        sIndividualProgression->LoadAccountRegexes();
        sIndividualProgression->EnableSetRepCommand = sConfigMgr->GetOption<bool>("IndividualProgression.EnableSetRepCommand", false);
        sIndividualProgression->EnableAllSpellRanks = sConfigMgr->GetOption<bool>("IndividualProgression.EnableAllSpellRanks", false);
        sIndividualProgression->LimitedSetRepCommand = sConfigMgr->GetOption<bool>("IndividualProgression.LimitedSetRepCommand", true);
        sIndividualProgression->sharedFactionIdsRegex = sConfigMgr->GetOption<std::string>("IndividualProgression.sharedFactionIdsRegex", "59|270|349|509|510|529|576|589|609|729|730|749|889|890|909");
        sIndividualProgression->BotAccountsMaxLevel = sConfigMgr->GetOption<uint8>("IndividualProgression.BotAccountsMaxLevel", 80);
        sIndividualProgression->LockLaterExpansionGear = sConfigMgr->GetOption<bool>("IndividualProgression.LockLaterExpansionGear", false);
        sIndividualProgression->BotAccountsFollowGroupCap = sConfigMgr->GetOption<bool>("IndividualProgression.BotAccountsFollowGroupCap", false);
        sIndividualProgression->ProfessionTierCap = sConfigMgr->GetOption<bool>("IndividualProgression.ProfessionTierCap", true);
        sIndividualProgression->mountLevelApprentice = sConfigMgr->GetOption<uint32>("IndividualProgression.MountLevel.Apprentice", 0);
        sIndividualProgression->mountLevelJourneyman = sConfigMgr->GetOption<uint32>("IndividualProgression.MountLevel.Journeyman", 0);
        sIndividualProgression->mountLevelExpert = sConfigMgr->GetOption<uint32>("IndividualProgression.MountLevel.Expert", 0);
        sIndividualProgression->mountLevelArtisan = sConfigMgr->GetOption<uint32>("IndividualProgression.MountLevel.Artisan", 0);
        sIndividualProgression->mountCostApprentice = sConfigMgr->GetOption<uint32>("IndividualProgression.MountCost.Apprentice", 0);
        sIndividualProgression->mountCostJourneyman = sConfigMgr->GetOption<uint32>("IndividualProgression.MountCost.Journeyman", 0);
        sIndividualProgression->mountCostExpert = sConfigMgr->GetOption<uint32>("IndividualProgression.MountCost.Expert", 0);
        sIndividualProgression->mountCostArtisan = sConfigMgr->GetOption<uint32>("IndividualProgression.MountCost.Artisan", 0);
        sIndividualProgression->mountPriceApprentice = sConfigMgr->GetOption<uint32>("IndividualProgression.MountPrice.Apprentice", 0);
        sIndividualProgression->mountPriceJourneyman = sConfigMgr->GetOption<uint32>("IndividualProgression.MountPrice.Journeyman", 0);
        sIndividualProgression->mountPriceExpert = sConfigMgr->GetOption<uint32>("IndividualProgression.MountPrice.Expert", 0);
        sIndividualProgression->mountPriceArtisan = sConfigMgr->GetOption<uint32>("IndividualProgression.MountPrice.Artisan", 0);
        sIndividualProgression->warEffortSupplyDivisor = sConfigMgr->GetOption<uint32>("IndividualProgression.AQ.WarEffortSupplyDivisor", 1);
        sIndividualProgression->warEffortSignets = sConfigMgr->GetOption<uint32>("IndividualProgression.AQ.WarEffortSignets", 1000);
        sIndividualProgression->broodCarapaceFragments = sConfigMgr->GetOption<uint32>("IndividualProgression.AQ.BroodCarapaceFragments", 200);
        sIndividualProgression->AllowVanillaRaidAccess = sConfigMgr->GetOption<bool>("IndividualProgression.AllowVanillaRaidAccess", true);
        sIndividualProgression->AutoAttune = sConfigMgr->GetOption<bool>("IndividualProgression.AutoAttune", false);
        sIndividualProgression->AVParity = sConfigMgr->GetOption<bool>("IndividualProgression.AV.Parity", true);
    }

    static void LoadXpValues()
    {
        if (sIndividualProgression->enabled && sIndividualProgression->questXpFix)
        {
            LOG_INFO("module", "Loading Quest XP cache....");
            uint32 questXpAmount = 0;
            QueryResult result = WorldDatabase.Query("SELECT entry, xpValue FROM custom_quest_xp");
            if (result)
            {
                do
                {
                    uint32 questId = (*result)[0].Get<uint32>();
                    uint32 xpValue = (*result)[1].Get<uint32>();
                    sIndividualProgression->questXpMap.insert({questId, xpValue});
                    questXpAmount++;
                } while (result->NextRow());
            }
            LOG_INFO("module", "Loaded {} quest XP values into cache", questXpAmount);
        }
    }

    // mounts_and_riding.sql sets the riding skill levels and costs and the mount levels and prices
    // once, when it is applied. The configured values are written over them here, before
    // World::SetInitialWorldSettings() loads item templates and trainers. 0 leaves the database as it is.
    static void ApplyMountSettings()
    {
        struct RidingTier
        {
            uint32 spellId;
            uint32 skillRank;
            uint32 level;
            uint32 cost;
            uint32 price;
            char const* vendorMounts;
        };

        // vendorMounts are the regular mounts that racial mount vendors and flying mount vendors sell for gold.
        // Reputation, PvP, holiday and other special mounts keep their price.
        RidingTier const tiers[] =
        {
            { SPELL_APPRENTICE_RIDING, 75, sIndividualProgression->mountLevelApprentice, sIndividualProgression->mountCostApprentice, sIndividualProgression->mountPriceApprentice,
                "1132,2411,2414,5655,5656,5665,5668,5864,5872,5873,8563,8588,8591,8592,8595,8629,8631,8632,"
                "13321,13322,13331,13332,13333,15277,15290,28481,28927,29220,29221,29222,29743,29744,46099,46100,46308,47100" },
            { SPELL_JOURNEYMAN_RIDING, 150, sIndividualProgression->mountLevelJourneyman, sIndividualProgression->mountCostJourneyman, sIndividualProgression->mountPriceJourneyman,
                "8586,12302,12303,12330,12351,12353,12354,13317,13326,13327,13328,13329,13334,15292,15293,"
                "18766,18767,18772,18773,18774,18776,18777,18778,18785,18786,18787,18788,18789,18790,18791,18793,18794,18795,18796,18797,18798,18902,"
                "28936,29223,29224,29745,29746,29747,47101" },
            { SPELL_EXPERT_RIDING, 225, sIndividualProgression->mountLevelExpert, sIndividualProgression->mountCostExpert, sIndividualProgression->mountPriceExpert,
                "25470,25471,25472,25474,25475,25476" },
            { SPELL_ARTISAN_RIDING, 300, sIndividualProgression->mountLevelArtisan, sIndividualProgression->mountCostArtisan, sIndividualProgression->mountPriceArtisan,
                "25473,25477,25527,25528,25529,25531,25532,25533" }
        };

        for (RidingTier const& tier : tiers)
        {
            // Every mount that requires this riding skill, so that no mount requires a higher level than the skill it needs
            if (tier.level)
            {
                WorldDatabase.DirectExecute("UPDATE `trainer_spell` SET `ReqLevel` = {} WHERE `SpellId` = {}", tier.level, tier.spellId);
                WorldDatabase.DirectExecute("UPDATE `item_template` SET `RequiredLevel` = {} WHERE `class` = {} AND `subclass` = {} AND `RequiredSkill` = {} AND `RequiredSkillRank` = {}",
                    tier.level, uint32(ITEM_CLASS_MISC), uint32(ITEM_SUBCLASS_JUNK_MOUNT), uint32(SKILL_RIDING), tier.skillRank);
            }

            if (tier.cost)
                WorldDatabase.DirectExecute("UPDATE `trainer_spell` SET `MoneyCost` = {} WHERE `SpellId` = {}", tier.cost, tier.spellId);

            // The sell price follows at a quarter of the price, so a mount cannot be sold back at a profit. Unsellable mounts (0) stay unsellable.
            if (tier.price)
                WorldDatabase.DirectExecute("UPDATE `item_template` SET `BuyPrice` = {}, `SellPrice` = IF(`SellPrice` = 0, 0, {}) WHERE `entry` IN ({})", tier.price, tier.price / 4, tier.vendorMounts);

            if (tier.level || tier.cost || tier.price)
                LOG_INFO("module", "IndividualProgression: riding spell {} set to level {}, cost {}, mount price {} (0 = unchanged)", tier.spellId, tier.level, tier.cost, tier.price);
        }

        // class_trainers.sql leaves these to the level 40 quests; with Apprentice Riding moved, the trainers teach them at the same level as AzerothCore does.
        if (uint32 level = sIndividualProgression->mountLevelApprentice)
        {
            WorldDatabase.DirectExecute("REPLACE INTO `trainer_spell` (`TrainerId`, `SpellId`, `MoneyCost`, `ReqSkillLine`, `ReqSkillRank`, `ReqAbility1`, `ReqAbility2`, `ReqAbility3`, `ReqLevel`, `VerifiedBuild`) VALUES "
                "(3, 13820, 3500, 0, 0, 0, 0, 0, {}, 0), "  // Summon Warhorse
                "(4, 34768, 3500, 0, 0, 0, 0, 0, {}, 0), "  // Summon Warhorse (Blood Elf)
                "(31, 1710, 10000, 0, 0, 0, 0, 0, {}, 0)",  // Summon Felsteed
                level, level, level);

            LOG_INFO("module", "IndividualProgression: paladin and warlock trainers teach Summon Warhorse and Summon Felsteed at level {}", level);
        }
    }

    // The Ahn'Qiraj war effort and the Brood of Nozdormu turn-in are sized for a full server. The configured amounts are
    // written to the world database here, before World::SetInitialWorldSettings() loads the quests, together with the
    // numbers in the English quest texts. The amounts are absolute and the texts are matched whatever number they hold,
    // so the database follows the config from any earlier value, including the stock one that a rerun SQL file writes back.
    static void ApplyAhnQirajQuestSettings()
    {
        // Every supply quest of the war effort on both factions, the first delivery and the repeatable one.
        // Stock they take 20 of their item, the leather quests 10.
        char const* const supplyQuests = "8492, 8493, 8494, 8495, 8499, 8500, 8503, 8504, 8505, 8506, 8509, 8510, 8517, 8518, 8520, 8521, "
            "8522, 8523, 8524, 8525, 8526, 8527, 8528, 8529, 8532, 8533, 8542, 8543, 8545, 8546, 8549, 8550, 8580, 8581, 8582, 8583, "
            "8604, 8605, 8607, 8608, 8609, 8610, 8611, 8612, 8613, 8614, 8615, 8616";
        char const* const leatherQuests = "8511, 8512, 8513, 8514, 8515, 8516, 8588, 8589, 8590, 8591, 8600, 8601";
        uint32 const stockSupplies = 20;
        uint32 const stockLeather = 10;

        uint32 divisor = sIndividualProgression->warEffortSupplyDivisor;
        uint32 signets = sIndividualProgression->warEffortSignets;
        uint32 fragments = sIndividualProgression->broodCarapaceFragments;

        // A quest that asks for 0 of its item can never be completed, so 0 falls back to the stock amount.
        if (!divisor)
        {
            LOG_ERROR("module", "IndividualProgression: AQ.WarEffortSupplyDivisor must be 1 or more, using 1");
            divisor = 1;
        }
        if (!signets)
        {
            LOG_ERROR("module", "IndividualProgression: AQ.WarEffortSignets must be 1 or more, using 1000");
            signets = 1000;
        }
        if (!fragments)
        {
            LOG_ERROR("module", "IndividualProgression: AQ.BroodCarapaceFragments must be 1 or more, using 200");
            fragments = 200;
        }

        // RequiredItemCount1 is a smallint unsigned; a larger value makes the UPDATE fail, and the quest keeps its old amount.
        uint32 const maxItemCount = 65535;
        if (signets > maxItemCount)
        {
            LOG_ERROR("module", "IndividualProgression: AQ.WarEffortSignets can be at most {}, using {}", maxItemCount, maxItemCount);
            signets = maxItemCount;
        }
        if (fragments > maxItemCount)
        {
            LOG_ERROR("module", "IndividualProgression: AQ.BroodCarapaceFragments can be at most {}, using {}", maxItemCount, maxItemCount);
            fragments = maxItemCount;
        }

        // Any divisor from the stock amount up gives one item; capping it here keeps the rounding below from overflowing.
        divisor = std::min(divisor, stockSupplies);

        // Rounded up, so every supply quest still asks for at least one item.
        uint32 const supplies = (stockSupplies + divisor - 1) / divisor;
        uint32 const leather = (stockLeather + divisor - 1) / divisor;

        WorldDatabase.DirectExecute("UPDATE `quest_template` SET `RequiredItemCount1` = {}, `LogDescription` = REGEXP_REPLACE(`LogDescription`, '^Bring [0-9]+ ', 'Bring {} ') WHERE `ID` IN ({})",
            supplies, supplies, supplyQuests);
        WorldDatabase.DirectExecute("UPDATE `quest_template` SET `RequiredItemCount1` = {}, `LogDescription` = REGEXP_REPLACE(`LogDescription`, '^Bring [0-9]+ ', 'Bring {} ') WHERE `ID` IN ({})",
            leather, leather, leatherQuests);

        // Complete the War Effort. Its quest log text names no number; the commanders' gossip reads the amount from the quest.
        WorldDatabase.DirectExecute("UPDATE `quest_template` SET `RequiredItemCount1` = {} WHERE `ID` IN (108850, 108855)", signets);

        // The Hand of the Righteous, the repeatable Brood of Nozdormu turn-in. Its reputation per turn-in is not changed here.
        WorldDatabase.DirectExecute("UPDATE `quest_template` SET `RequiredItemCount1` = {}, `LogDescription` = REGEXP_REPLACE(`LogDescription`, '^Collect [0-9]+ ', 'Collect {} ') WHERE `ID` = 8302",
            fragments, fragments);

        // The supply quests' own texts spell the amount out. Each entry is the words around the number in one text,
        // so the replacement cannot reach another number in it ("Two for the Alliance, one for me" in 8524 stays).
        struct SpelledAmount
        {
            char const* table;
            char const* column;
            uint32 questId;
            char const* before;
            char const* after;
            bool isLeather;
            bool capitalized;
        };

        SpelledAmount const spelledAmounts[] =
        {
            { "quest_template", "QuestDescription", 8492, "stacks of ", "", false, false },
            { "quest_template", "QuestDescription", 8494, "stacks of ", "", false, false },
            { "quest_template", "QuestDescription", 8495, "another stack of ", " iron bars", false, false },
            { "quest_template", "QuestDescription", 8504, "gather up ", " more", false, false },
            { "quest_template", "QuestDescription", 8512, "a stack of ", "", true, false },
            { "quest_template", "QuestDescription", 8527, "another ", " roast raptor", false, false },
            { "quest_offer_reward", "RewardText", 8495, "", " iron bars!", false, true },
            { "quest_offer_reward", "RewardText", 8499, "That's ", " down", false, false },
            { "quest_offer_reward", "RewardText", 8503, "That's another ", " down", false, false },
            { "quest_offer_reward", "RewardText", 8525, "another ", " albacore", false, false },
            { "quest_offer_reward", "RewardText", 8532, "bringing in another ", "", false, false },
            { "quest_offer_reward", "RewardText", 8545, "another ", " mithril bars", false, false },
            { "quest_offer_reward", "RewardText", 8546, "Another ", " bars", false, false },
            { "quest_request_items", "CompletionText", 8492, "those ", " bars of copper", false, false },
            { "quest_request_items", "CompletionText", 8494, "those ", " bars of iron", false, false },
            { "quest_request_items", "CompletionText", 8495, "another stack of ", " iron bars", false, false },
            { "quest_request_items", "CompletionText", 8504, "gather up ", " more", false, false },
            { "quest_request_items", "CompletionText", 8512, "a stack of ", "", true, false },
            { "quest_request_items", "CompletionText", 8517, "the ", " linen bandages", false, false },
            { "quest_request_items", "CompletionText", 8520, "those ", " silk bandages", false, false },
            { "quest_request_items", "CompletionText", 8527, "another ", " roast raptor", false, false },
            { "quest_request_items", "CompletionText", 8532, "the ", " copper bars", false, false },
            { "quest_request_items", "CompletionText", 8583, "at least ", " purple lotus", false, false },
            { "quest_request_items", "CompletionText", 8588, "at least ", " for me", true, false },
            { "quest_request_items", "CompletionText", 8590, "the ", " thick leather", true, false },
            { "quest_request_items", "CompletionText", 8600, "slice off ", " rugged leather", true, false }
        };

        // supplies is at most 20 and leather at most 10, as the divisor is at least 1.
        static char const* const numberWords[] =
        {
            "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
            "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen", "twenty"
        };

        auto sqlString = [](std::string const& text)
        {
            std::string escaped;
            for (char c : text)
            {
                if (c == '\'')
                    escaped += '\'';
                escaped += c;
            }
            return escaped;
        };

        for (SpelledAmount const& amount : spelledAmounts)
        {
            std::string word = numberWords[amount.isLeather ? leather : supplies];
            if (amount.capitalized)
                word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));

            std::string const before = sqlString(amount.before);
            std::string const after = sqlString(amount.after);
            WorldDatabase.DirectExecute("UPDATE `{}` SET `{}` = REGEXP_REPLACE(`{}`, '{}[A-Za-z]+{}', '{}{}{}') WHERE `ID` = {}",
                amount.table, amount.column, amount.column, before, after, before, word, after, amount.questId);
        }

        LOG_INFO("module", "IndividualProgression: war effort supply quests take {} (leather {}), Complete the War Effort {} signets, The Hand of the Righteous {} fragments",
            supplies, leather, signets, fragments);
    }

    // Writes a feature's ipp_pet_* or ipp_prof_* data to the core tables before they load, only while it is on (README, VanillaProfessions).
    // Per core table <x>: <prefix><x> is what the module wants, <prefix>applied_<x> what was written last, <prefix>backup_<x> the core values it replaced.
    // Undo goes by <prefix>applied_<x>, not the current <prefix><x>, so a module update that changes or drops rows still gets the core values back.
    // An AzerothCore update that changes part of a written row, or deletes a replaced row, is not followed at restore (README, Known limits).
    struct DatabaseFeature
    {
        std::string name;                 // the feature's row in stateTable
        std::string stateTable;           // "ipp_pet_state" or "ipp_prof_state"
        std::string noun;                 // log lines: "hunter pet", "warlock pet", "profession"
        std::vector<std::string> seed;    // applied by the version before ipp_pet_applied_*: that wrote ipp_pet_<x>
        std::vector<std::string> apply;   // every startup while on
        std::vector<std::string> restore; // first startup after turning it off
        std::vector<std::string> clear;   // run before apply when not applied (professions: empty applied and backup tables)
        bool restoreBeforeApply = false;  // professions: an apply while applied runs restore first
        std::vector<std::pair<std::string, std::string>> columns; // every (table, column) the statements name, except the state table
    };

    using ColumnList = std::vector<std::pair<std::string, std::string>>;

    static void AddColumns(ColumnList& list, std::vector<std::string> const& tables, std::vector<std::string> const& columns)
    {
        for (std::string const& table : tables)
            for (std::string const& column : columns)
                list.emplace_back(table, column);
    }

    static std::string ToLower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    // AzerothCore stops the worldserver on a statement that fails with errno 1054, 1146 or 1064 (unknown column,
    // missing table, syntax error), also inside a transaction. So everything a feature's statements name is looked up
    // in information_schema first. Table names are compared as they are, column names without regard to case, as MySQL
    // does (the SQL files write `SpellID` where the table has `SpellId`). Logs and returns true when something is missing.
    static bool MissingColumns(DatabaseFeature const& feature, ColumnList const& wanted)
    {
        std::set<std::string> tables;
        for (auto const& entry : wanted)
            tables.insert(entry.first);

        std::string tableList;
        for (std::string const& table : tables)
            tableList += (tableList.empty() ? "'" : ", '") + table + "'";

        std::set<std::pair<std::string, std::string>> found;
        if (!tableList.empty())
        {
            // No rows at all when none of the tables exist.
            QueryResult result = WorldDatabase.Query("SELECT TABLE_NAME, COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME IN ({})", tableList);
            if (result)
            {
                do
                {
                    Field* fields = result->Fetch();
                    found.emplace(fields[0].Get<std::string>(), ToLower(fields[1].Get<std::string>()));
                } while (result->NextRow());
            }
        }

        std::set<std::pair<std::string, std::string>> reported;
        std::string missing;
        for (auto const& entry : wanted)
        {
            if (found.count({ entry.first, ToLower(entry.second) }) || !reported.insert(entry).second)
                continue;

            missing += (missing.empty() ? "" : ", ") + entry.first + "." + entry.second;
        }

        if (missing.empty())
            return false;

        LOG_ERROR("module", "IndividualProgression: {} data left as it is, missing in the world database: {} (are the module's world SQL files applied?)", feature.noun, missing);
        return true;
    }

    static void ApplyDatabaseFeature(DatabaseFeature const& feature, bool on)
    {
        // Without these columns the state query below would stop the worldserver.
        if (MissingColumns(feature, { { feature.stateTable, "feature" }, { feature.stateTable, "applied" }, { feature.stateTable, "commit_token" } }))
            return;

        // Always one row unless the query fails.
        QueryResult state = WorldDatabase.Query("SELECT IFNULL(MAX(`applied`), 0), IFNULL(MAX(`commit_token`), 0) FROM `{}` WHERE `feature` = '{}'", feature.stateTable, feature.name);
        if (!state)
        {
            LOG_ERROR("module", "IndividualProgression: reading {} failed, {} data left as it is (are the module's world SQL files applied?)", feature.stateTable, feature.noun);
            return;
        }

        bool applied = (*state)[0].Get<uint8>() != 0;
        uint32 commitToken = (*state)[1].Get<uint32>();

        if (!on && !applied)
            return;

        if (MissingColumns(feature, feature.columns))
            return;

        auto trans = WorldDatabase.BeginTransaction();
        if (on && !applied)
            for (std::string const& sql : feature.clear)
                trans->Append(sql);
        if (applied && commitToken == 0)
            for (std::string const& sql : feature.seed)
                trans->Append(sql);
        if (on && applied && feature.restoreBeforeApply)
            for (std::string const& sql : feature.restore)
                trans->Append(sql);
        for (std::string const& sql : on ? feature.apply : feature.restore)
            trans->Append(sql);
        trans->Append("REPLACE INTO `{}` (`feature`, `applied`, `commit_token`) VALUES ('{}', {}, {})",
            feature.stateTable, feature.name, on ? 1 : 0, commitToken + 1);
        WorldDatabase.DirectCommitTransaction(trans);

        // DirectCommitTransaction rolls back and only logs on failure. The token changes only if this transaction
        // went through, also when a re-apply leaves `applied` as it was. (Not if the connection drops halfway:
        // MySQLConnection reconnects and runs the remaining statements in autocommit, everywhere in AzerothCore.)
        QueryResult result = WorldDatabase.Query("SELECT `commit_token` FROM `{}` WHERE `feature` = '{}'", feature.stateTable, feature.name);
        if (!result || (*result)[0].Get<uint32>() != commitToken + 1)
        {
            LOG_ERROR("module", "IndividualProgression: writing the {} data failed, see the SQL errors above", feature.noun);
            return;
        }

        LOG_INFO("module", "IndividualProgression: {} data {}", feature.noun, on ? "applied" : "removed, AzerothCore values restored");
    }

    static void ApplyPetDatabaseSettings()
    {
        // Per table the apply steps are: put back the core rows of keys no longer in ipp_pet_<x> (where they
        // still hold what was written) and forget them; back up the core rows about to be replaced that are not
        // ours; write ipp_pet_<x>; record it as written.
        ColumnList hunterColumns;
        AddColumns(hunterColumns, { "creature_template", "ipp_pet_spell_data_id", "ipp_pet_applied_spell_data_id", "ipp_pet_backup_spell_data_id" }, { "entry", "PetSpellDataId" });
        AddColumns(hunterColumns, { "creaturespelldata_dbc", "ipp_pet_creaturespelldata", "ipp_pet_applied_creaturespelldata", "ipp_pet_backup_creaturespelldata" },
            { "ID", "Spells_1", "Spells_2", "Spells_3", "Spells_4", "Availability_1", "Availability_2", "Availability_3", "Availability_4" });

        static DatabaseFeature const hunter
        {
            "hunter", "ipp_pet_state", "hunter pet",
            {
                "DELETE FROM `ipp_pet_applied_spell_data_id`",
                "INSERT INTO `ipp_pet_applied_spell_data_id` SELECT * FROM `ipp_pet_spell_data_id`",
                "DELETE FROM `ipp_pet_applied_creaturespelldata`",
                "INSERT INTO `ipp_pet_applied_creaturespelldata` SELECT * FROM `ipp_pet_creaturespelldata`",
            },
            {
                // creature_template.PetSpellDataId
                "UPDATE `creature_template` ct JOIN `ipp_pet_applied_spell_data_id` a ON a.`entry` = ct.`entry` JOIN `ipp_pet_backup_spell_data_id` b ON b.`entry` = a.`entry` "
                    "LEFT JOIN `ipp_pet_spell_data_id` m ON m.`entry` = a.`entry` SET ct.`PetSpellDataId` = b.`PetSpellDataId` WHERE m.`entry` IS NULL AND ct.`PetSpellDataId` = a.`PetSpellDataId`",
                "DELETE b FROM `ipp_pet_backup_spell_data_id` b LEFT JOIN `ipp_pet_spell_data_id` m ON m.`entry` = b.`entry` WHERE m.`entry` IS NULL",
                "REPLACE INTO `ipp_pet_backup_spell_data_id` (`entry`, `PetSpellDataId`) SELECT ct.`entry`, ct.`PetSpellDataId` FROM `creature_template` ct "
                    "JOIN `ipp_pet_spell_data_id` m ON m.`entry` = ct.`entry` LEFT JOIN `ipp_pet_applied_spell_data_id` a ON a.`entry` = ct.`entry` "
                    "WHERE a.`entry` IS NULL OR ct.`PetSpellDataId` <> a.`PetSpellDataId`",
                "UPDATE `creature_template` ct JOIN `ipp_pet_spell_data_id` m ON m.`entry` = ct.`entry` SET ct.`PetSpellDataId` = m.`PetSpellDataId`",
                "DELETE FROM `ipp_pet_applied_spell_data_id`",
                "INSERT INTO `ipp_pet_applied_spell_data_id` SELECT * FROM `ipp_pet_spell_data_id`",
                // creaturespelldata_dbc
                "DELETE c FROM `creaturespelldata_dbc` c JOIN `ipp_pet_applied_creaturespelldata` a ON a.`ID` = c.`ID` LEFT JOIN `ipp_pet_creaturespelldata` m ON m.`ID` = a.`ID` "
                    "WHERE m.`ID` IS NULL AND (c.`Spells_1`, c.`Spells_2`, c.`Spells_3`, c.`Spells_4`, c.`Availability_1`, c.`Availability_2`, c.`Availability_3`, c.`Availability_4`) "
                    "= (a.`Spells_1`, a.`Spells_2`, a.`Spells_3`, a.`Spells_4`, a.`Availability_1`, a.`Availability_2`, a.`Availability_3`, a.`Availability_4`)",
                "INSERT IGNORE INTO `creaturespelldata_dbc` SELECT b.* FROM `ipp_pet_backup_creaturespelldata` b LEFT JOIN `ipp_pet_creaturespelldata` m ON m.`ID` = b.`ID` WHERE m.`ID` IS NULL",
                "DELETE b FROM `ipp_pet_backup_creaturespelldata` b LEFT JOIN `ipp_pet_creaturespelldata` m ON m.`ID` = b.`ID` WHERE m.`ID` IS NULL",
                "REPLACE INTO `ipp_pet_backup_creaturespelldata` SELECT c.* FROM `creaturespelldata_dbc` c JOIN `ipp_pet_creaturespelldata` m ON m.`ID` = c.`ID` "
                    "LEFT JOIN `ipp_pet_applied_creaturespelldata` a ON a.`ID` = c.`ID` WHERE a.`ID` IS NULL "
                    "OR (c.`Spells_1`, c.`Spells_2`, c.`Spells_3`, c.`Spells_4`, c.`Availability_1`, c.`Availability_2`, c.`Availability_3`, c.`Availability_4`) "
                    "<> (a.`Spells_1`, a.`Spells_2`, a.`Spells_3`, a.`Spells_4`, a.`Availability_1`, a.`Availability_2`, a.`Availability_3`, a.`Availability_4`)",
                "REPLACE INTO `creaturespelldata_dbc` SELECT * FROM `ipp_pet_creaturespelldata`",
                "DELETE FROM `ipp_pet_applied_creaturespelldata`",
                "INSERT INTO `ipp_pet_applied_creaturespelldata` SELECT * FROM `ipp_pet_creaturespelldata`",
            },
            {
                "UPDATE `creature_template` ct JOIN `ipp_pet_applied_spell_data_id` a ON a.`entry` = ct.`entry` JOIN `ipp_pet_backup_spell_data_id` b ON b.`entry` = a.`entry` "
                    "SET ct.`PetSpellDataId` = b.`PetSpellDataId` WHERE ct.`PetSpellDataId` = a.`PetSpellDataId`",
                "DELETE c FROM `creaturespelldata_dbc` c JOIN `ipp_pet_applied_creaturespelldata` a ON a.`ID` = c.`ID` "
                    "WHERE (c.`Spells_1`, c.`Spells_2`, c.`Spells_3`, c.`Spells_4`, c.`Availability_1`, c.`Availability_2`, c.`Availability_3`, c.`Availability_4`) "
                    "= (a.`Spells_1`, a.`Spells_2`, a.`Spells_3`, a.`Spells_4`, a.`Availability_1`, a.`Availability_2`, a.`Availability_3`, a.`Availability_4`)",
                "INSERT IGNORE INTO `creaturespelldata_dbc` SELECT * FROM `ipp_pet_backup_creaturespelldata`",
                "DELETE FROM `ipp_pet_applied_spell_data_id`",
                "DELETE FROM `ipp_pet_backup_spell_data_id`",
                "DELETE FROM `ipp_pet_applied_creaturespelldata`",
                "DELETE FROM `ipp_pet_backup_creaturespelldata`",
            },
            {},
            false,
            hunterColumns
        };

        ColumnList warlockColumns;
        AddColumns(warlockColumns, { "creature_template", "ipp_pet_trainer_npcflag", "ipp_pet_applied_trainer_npcflag", "ipp_pet_backup_trainer_npcflag" }, { "entry", "npcflag" });
        AddColumns(warlockColumns, { "npc_vendor", "ipp_pet_npc_vendor", "ipp_pet_applied_npc_vendor", "ipp_pet_backup_npc_vendor" },
            { "entry", "item", "ExtendedCost", "slot", "maxcount", "incrtime", "VerifiedBuild" });
        AddColumns(warlockColumns, { "item_template", "ipp_pet_grimoire", "ipp_pet_applied_grimoire", "ipp_pet_backup_grimoire" },
            { "entry", "spellid_1", "spellid_2", "spelltrigger_2", "description" });

        static DatabaseFeature const warlock
        {
            "warlock", "ipp_pet_state", "warlock pet",
            {
                "DELETE FROM `ipp_pet_applied_trainer_npcflag`",
                "INSERT INTO `ipp_pet_applied_trainer_npcflag` SELECT * FROM `ipp_pet_trainer_npcflag`",
                "DELETE FROM `ipp_pet_applied_npc_vendor`",
                "INSERT INTO `ipp_pet_applied_npc_vendor` SELECT * FROM `ipp_pet_npc_vendor`",
                "DELETE FROM `ipp_pet_applied_grimoire`",
                "INSERT INTO `ipp_pet_applied_grimoire` SELECT * FROM `ipp_pet_grimoire`",
            },
            {
                // creature_template.npcflag
                "UPDATE `creature_template` ct JOIN `ipp_pet_applied_trainer_npcflag` a ON a.`entry` = ct.`entry` JOIN `ipp_pet_backup_trainer_npcflag` b ON b.`entry` = a.`entry` "
                    "LEFT JOIN `ipp_pet_trainer_npcflag` m ON m.`entry` = a.`entry` SET ct.`npcflag` = b.`npcflag` WHERE m.`entry` IS NULL AND ct.`npcflag` = a.`npcflag`",
                "DELETE b FROM `ipp_pet_backup_trainer_npcflag` b LEFT JOIN `ipp_pet_trainer_npcflag` m ON m.`entry` = b.`entry` WHERE m.`entry` IS NULL",
                "REPLACE INTO `ipp_pet_backup_trainer_npcflag` (`entry`, `npcflag`) SELECT ct.`entry`, ct.`npcflag` FROM `creature_template` ct "
                    "JOIN `ipp_pet_trainer_npcflag` m ON m.`entry` = ct.`entry` LEFT JOIN `ipp_pet_applied_trainer_npcflag` a ON a.`entry` = ct.`entry` "
                    "WHERE a.`entry` IS NULL OR ct.`npcflag` <> a.`npcflag`",
                "UPDATE `creature_template` ct JOIN `ipp_pet_trainer_npcflag` m ON m.`entry` = ct.`entry` SET ct.`npcflag` = m.`npcflag`",
                "DELETE FROM `ipp_pet_applied_trainer_npcflag`",
                "INSERT INTO `ipp_pet_applied_trainer_npcflag` SELECT * FROM `ipp_pet_trainer_npcflag`",
                // npc_vendor: the module replaces the whole list of each vendor in ipp_pet_npc_vendor
                "DELETE v FROM `npc_vendor` v JOIN `ipp_pet_applied_npc_vendor` a ON a.`entry` = v.`entry` AND a.`item` = v.`item` AND a.`ExtendedCost` = v.`ExtendedCost` AND a.`slot` = v.`slot` AND a.`maxcount` = v.`maxcount` AND a.`incrtime` = v.`incrtime` AND a.`VerifiedBuild` <=> v.`VerifiedBuild` "
                    "WHERE v.`entry` NOT IN (SELECT `entry` FROM `ipp_pet_npc_vendor`)",
                "INSERT IGNORE INTO `npc_vendor` SELECT * FROM `ipp_pet_backup_npc_vendor` WHERE `entry` NOT IN (SELECT `entry` FROM `ipp_pet_npc_vendor`)",
                "DELETE FROM `ipp_pet_backup_npc_vendor` WHERE `entry` NOT IN (SELECT `entry` FROM `ipp_pet_npc_vendor`)",
                "REPLACE INTO `ipp_pet_backup_npc_vendor` SELECT v.* FROM `npc_vendor` v "
                    "LEFT JOIN `ipp_pet_applied_npc_vendor` a ON a.`entry` = v.`entry` AND a.`item` = v.`item` AND a.`ExtendedCost` = v.`ExtendedCost` AND a.`slot` = v.`slot` AND a.`maxcount` = v.`maxcount` AND a.`incrtime` = v.`incrtime` AND a.`VerifiedBuild` <=> v.`VerifiedBuild` "
                    "WHERE v.`entry` IN (SELECT `entry` FROM `ipp_pet_npc_vendor`) AND a.`entry` IS NULL",
                "DELETE FROM `npc_vendor` WHERE `entry` IN (SELECT `entry` FROM `ipp_pet_npc_vendor`)",
                "INSERT INTO `npc_vendor` SELECT * FROM `ipp_pet_npc_vendor`",
                "DELETE FROM `ipp_pet_applied_npc_vendor`",
                "INSERT INTO `ipp_pet_applied_npc_vendor` SELECT * FROM `ipp_pet_npc_vendor`",
                // item_template: the grimoires' learn spells
                "UPDATE `item_template` it JOIN `ipp_pet_applied_grimoire` a ON a.`entry` = it.`entry` JOIN `ipp_pet_backup_grimoire` b ON b.`entry` = a.`entry` "
                    "LEFT JOIN `ipp_pet_grimoire` m ON m.`entry` = a.`entry` "
                    "SET it.`spellid_1` = b.`spellid_1`, it.`spellid_2` = b.`spellid_2`, it.`spelltrigger_2` = b.`spelltrigger_2`, it.`description` = b.`description` "
                    "WHERE m.`entry` IS NULL AND (it.`spellid_1`, it.`spellid_2`, it.`spelltrigger_2`, it.`description`) = (a.`spellid_1`, a.`spellid_2`, a.`spelltrigger_2`, a.`description`)",
                "DELETE b FROM `ipp_pet_backup_grimoire` b LEFT JOIN `ipp_pet_grimoire` m ON m.`entry` = b.`entry` WHERE m.`entry` IS NULL",
                "REPLACE INTO `ipp_pet_backup_grimoire` (`entry`, `spellid_1`, `spellid_2`, `spelltrigger_2`, `description`) "
                    "SELECT it.`entry`, it.`spellid_1`, it.`spellid_2`, it.`spelltrigger_2`, it.`description` FROM `item_template` it "
                    "JOIN `ipp_pet_grimoire` m ON m.`entry` = it.`entry` LEFT JOIN `ipp_pet_applied_grimoire` a ON a.`entry` = it.`entry` "
                    "WHERE a.`entry` IS NULL OR (it.`spellid_1`, it.`spellid_2`, it.`spelltrigger_2`, it.`description`) <> (a.`spellid_1`, a.`spellid_2`, a.`spelltrigger_2`, a.`description`)",
                "UPDATE `item_template` it JOIN `ipp_pet_grimoire` m ON m.`entry` = it.`entry` "
                    "SET it.`spellid_1` = m.`spellid_1`, it.`spellid_2` = m.`spellid_2`, it.`spelltrigger_2` = m.`spelltrigger_2`, it.`description` = m.`description`",
                "DELETE FROM `ipp_pet_applied_grimoire`",
                "INSERT INTO `ipp_pet_applied_grimoire` SELECT * FROM `ipp_pet_grimoire`",
            },
            {
                "UPDATE `creature_template` ct JOIN `ipp_pet_applied_trainer_npcflag` a ON a.`entry` = ct.`entry` JOIN `ipp_pet_backup_trainer_npcflag` b ON b.`entry` = a.`entry` "
                    "SET ct.`npcflag` = b.`npcflag` WHERE ct.`npcflag` = a.`npcflag`",
                "DELETE v FROM `npc_vendor` v JOIN `ipp_pet_applied_npc_vendor` a ON a.`entry` = v.`entry` AND a.`item` = v.`item` AND a.`ExtendedCost` = v.`ExtendedCost` AND a.`slot` = v.`slot` AND a.`maxcount` = v.`maxcount` AND a.`incrtime` = v.`incrtime` AND a.`VerifiedBuild` <=> v.`VerifiedBuild`",
                "INSERT IGNORE INTO `npc_vendor` SELECT * FROM `ipp_pet_backup_npc_vendor`",
                "UPDATE `item_template` it JOIN `ipp_pet_applied_grimoire` a ON a.`entry` = it.`entry` JOIN `ipp_pet_backup_grimoire` b ON b.`entry` = a.`entry` "
                    "SET it.`spellid_1` = b.`spellid_1`, it.`spellid_2` = b.`spellid_2`, it.`spelltrigger_2` = b.`spelltrigger_2`, it.`description` = b.`description` "
                    "WHERE (it.`spellid_1`, it.`spellid_2`, it.`spelltrigger_2`, it.`description`) = (a.`spellid_1`, a.`spellid_2`, a.`spelltrigger_2`, a.`description`)",
                "DELETE FROM `ipp_pet_applied_trainer_npcflag`",
                "DELETE FROM `ipp_pet_backup_trainer_npcflag`",
                "DELETE FROM `ipp_pet_applied_npc_vendor`",
                "DELETE FROM `ipp_pet_backup_npc_vendor`",
                "DELETE FROM `ipp_pet_applied_grimoire`",
                "DELETE FROM `ipp_pet_backup_grimoire`",
            },
            {},
            false,
            warlockColumns
        };

        ApplyDatabaseFeature(hunter, sIndividualProgression->HunterPetsActive());
        ApplyDatabaseFeature(warlock, sIndividualProgression->DemonTrainersActive());
    }

    // Profession data (README, VanillaProfessions): the statements and the columns ApplyDatabaseFeature checks come from the same descriptors.
    // Every apply starts from a restore (or empty applied and backup tables), so the end state does not depend on which base files changed.
    struct RowTable
    {
        char const* table;
        std::vector<char const*> key;
        std::vector<char const*> columns;       // every column of the core table
        char const* removeTable;                // nullptr: the module deletes no core rows from this table
        std::vector<char const*> removeColumns; // the columns of removeTable
        char const* removeMatch;                // r = removal row, c = core row; leaves out rows kept on the core table (trainer 651, creatures 119187, 118754, 118771, 121087)
    };

    struct ColumnTable
    {
        char const* table;
        char const* key;
        std::vector<char const*> columns;       // the owned columns; NULL in ipp_prof_<t> = not set
    };

    static std::string Quoted(std::string const& name)
    {
        return "`" + name + "`";
    }

    // "`a`, `b`", or "c.`a`, c.`b`" with a prefix.
    static std::string NameList(std::vector<char const*> const& columns, std::string const& prefix = "")
    {
        std::string text;
        for (char const* column : columns)
            text += (text.empty() ? "" : ", ") + prefix + Quoted(column);
        return text;
    }

    // "x.`a` <=> y.`a` AND x.`b` <=> y.`b`"
    static std::string EqualList(std::vector<char const*> const& columns, std::string const& x, std::string const& y, char const* op)
    {
        std::string text;
        for (char const* column : columns)
            text += (text.empty() ? "" : " AND ") + x + "." + Quoted(column) + " " + op + " " + y + "." + Quoted(column);
        return text;
    }

    // The core table and its three module tables.
    static std::vector<std::string> TableNames(std::string const& table)
    {
        return { table, "ipp_prof_" + table, "ipp_prof_applied_" + table, "ipp_prof_backup_" + table };
    }

    static DatabaseFeature BuildProfessionFeature()
    {
        std::vector<RowTable> rowTables =
        {
            { "trainer", { "Id" }, { "Id", "Type", "Requirement", "Greeting", "VerifiedBuild" }, nullptr, {}, nullptr },
            { "trainer_spell", { "TrainerId", "SpellId" },
                { "TrainerId", "SpellId", "MoneyCost", "ReqSkillLine", "ReqSkillRank", "ReqAbility1", "ReqAbility2", "ReqAbility3", "ReqLevel", "VerifiedBuild" },
                "ipp_prof_trainer_spell_remove", { "TrainerId", "SpellId" },
                "(r.`TrainerId` = 0 OR r.`TrainerId` = c.`TrainerId`) AND r.`SpellId` = c.`SpellId` AND c.`TrainerId` <> 651" },
            { "creature_default_trainer", { "CreatureId" }, { "CreatureId", "TrainerId" },
                "ipp_prof_creature_default_trainer_remove", { "CreatureId" },
                "r.`CreatureId` = c.`CreatureId` AND c.`CreatureId` NOT IN (119187, 118754, 118771, 121087)" },
            { "conditions",
                { "SourceTypeOrReferenceId", "SourceGroup", "SourceEntry", "SourceId", "ElseGroup", "ConditionTypeOrReference", "ConditionTarget", "ConditionValue1", "ConditionValue2", "ConditionValue3" },
                { "SourceTypeOrReferenceId", "SourceGroup", "SourceEntry", "SourceId", "ElseGroup", "ConditionTypeOrReference", "ConditionTarget", "ConditionValue1", "ConditionValue2", "ConditionValue3",
                    "NegativeCondition", "ErrorType", "ErrorTextId", "ScriptName", "Comment" },
                "ipp_prof_conditions_remove", { "SourceGroup" },
                "r.`SourceGroup` = c.`SourceGroup` AND c.`SourceTypeOrReferenceId` = 15 AND c.`SourceEntry` = 0 AND c.`ConditionTypeOrReference` = 7" },
            { "npc_vendor", { "entry", "item", "ExtendedCost" }, { "entry", "slot", "item", "maxcount", "incrtime", "ExtendedCost", "VerifiedBuild" },
                "ipp_prof_npc_vendor_remove", { "entry", "item" },
                "(r.`entry` = 0 OR r.`entry` = c.`entry`) AND r.`item` = c.`item` AND c.`entry` NOT IN (119187, 118754, 118771, 121087)" },
            { "item_template_locale", { "ID", "locale" }, { "ID", "locale", "Name", "Description", "VerifiedBuild" },
                "ipp_prof_item_template_locale_remove", { "ID", "locale" },
                "r.`ID` = c.`ID` AND (r.`locale` = '' OR r.`locale` = c.`locale`)" },
        };

        std::vector<ColumnTable> columnTables =
        {
            { "creature_template", "entry", { "subname", "npcflag", "type_flags" } },
            { "quest_template", "ID", { "RewardItem1", "RewardItem2", "RewardItem3", "RewardItem4", "RewardAmount1", "RewardAmount2", "RewardAmount3", "RewardAmount4" } },
            { "item_template", "entry", { "description", "spellid_1", "spellcharges_1", "spellppmRate_1", "RequiredLevel", "SellPrice" } },
        };

        DatabaseFeature feature;
        feature.name = "professions";
        feature.stateTable = "ipp_prof_state";
        feature.noun = "profession";
        feature.restoreBeforeApply = true;

        // Restore (or clear) of every table first, then apply of every table.
        std::vector<std::string> restore, clear, apply;

        for (RowTable const& table : rowTables)
        {
            std::string const t = Quoted(table.table);
            std::string const m = Quoted(std::string("ipp_prof_") + table.table);
            std::string const a = Quoted(std::string("ipp_prof_applied_") + table.table);
            std::string const b = Quoted(std::string("ipp_prof_backup_") + table.table);
            std::string const columns = NameList(table.columns);

            // Core rows still equal to what was written go; what they replaced comes back.
            restore.push_back("DELETE c FROM " + t + " c JOIN " + a + " a ON " + EqualList(table.key, "a", "c", "=") + " WHERE " + EqualList(table.columns, "c", "a", "<=>"));
            restore.push_back("INSERT IGNORE INTO " + t + " (" + columns + ") SELECT " + columns + " FROM " + b);
            restore.push_back("DELETE FROM " + a);
            restore.push_back("DELETE FROM " + b);
            clear.push_back("DELETE FROM " + a);
            clear.push_back("DELETE FROM " + b);

            // Back up the core rows about to be replaced or removed, delete them, write the wanted rows.
            std::string condition = "EXISTS (SELECT 1 FROM " + m + " m WHERE " + EqualList(table.key, "m", "c", "=") + ")";
            if (table.removeTable)
                condition += " OR EXISTS (SELECT 1 FROM " + Quoted(table.removeTable) + " r WHERE " + table.removeMatch + ")";
            apply.push_back("INSERT IGNORE INTO " + b + " (" + columns + ") SELECT " + NameList(table.columns, "c.") + " FROM " + t + " c WHERE " + condition);
            apply.push_back("DELETE c FROM " + t + " c WHERE " + condition);
            apply.push_back("INSERT INTO " + t + " (" + columns + ") SELECT " + columns + " FROM " + m);
            apply.push_back("INSERT INTO " + a + " (" + columns + ") SELECT " + columns + " FROM " + m);

            AddColumns(feature.columns, TableNames(table.table), std::vector<std::string>(table.columns.begin(), table.columns.end()));
            if (table.removeTable)
                AddColumns(feature.columns, std::vector<std::string>{ table.removeTable }, std::vector<std::string>(table.removeColumns.begin(), table.removeColumns.end()));
        }

        for (ColumnTable const& table : columnTables)
        {
            std::string const t = Quoted(table.table);
            std::string const m = Quoted(std::string("ipp_prof_") + table.table);
            std::string const a = Quoted(std::string("ipp_prof_applied_") + table.table);
            std::string const b = Quoted(std::string("ipp_prof_backup_") + table.table);
            std::string const k = Quoted(table.key);
            std::string const keyAndColumns = k + ", " + NameList(table.columns);

            // A column goes back where it still holds what was written.
            for (char const* column : table.columns)
            {
                std::string const c = Quoted(column);
                restore.push_back("UPDATE " + t + " JOIN " + a + " ON " + a + "." + k + " = " + t + "." + k + " JOIN " + b + " ON " + b + "." + k + " = " + a + "." + k +
                    " SET " + t + "." + c + " = " + b + "." + c + " WHERE " + a + "." + c + " IS NOT NULL AND " + t + "." + c + " <=> " + a + "." + c);
            }
            restore.push_back("DELETE FROM " + a);
            restore.push_back("DELETE FROM " + b);
            clear.push_back("DELETE FROM " + a);
            clear.push_back("DELETE FROM " + b);

            // Back up the columns about to be set (NULL for the ones the module leaves alone), then set them.
            std::string backupColumns = t + "." + k;
            for (char const* column : table.columns)
                backupColumns += ", IF(" + m + "." + Quoted(column) + " IS NULL, NULL, " + t + "." + Quoted(column) + ")";
            apply.push_back("INSERT INTO " + b + " (" + keyAndColumns + ") SELECT " + backupColumns + " FROM " + t + " JOIN " + m + " ON " + m + "." + k + " = " + t + "." + k);
            for (char const* column : table.columns)
            {
                std::string const c = Quoted(column);
                apply.push_back("UPDATE " + t + " JOIN " + m + " ON " + m + "." + k + " = " + t + "." + k + " SET " + t + "." + c + " = " + m + "." + c + " WHERE " + m + "." + c + " IS NOT NULL");
            }
            apply.push_back("INSERT INTO " + a + " (" + keyAndColumns + ") SELECT " + keyAndColumns + " FROM " + m);

            std::vector<std::string> columns { table.key };
            columns.insert(columns.end(), table.columns.begin(), table.columns.end());
            AddColumns(feature.columns, TableNames(table.table), columns);
        }

        feature.restore = restore;
        feature.clear = clear;
        feature.apply = apply;
        return feature;
    }

    // Bracket 51-60 of Alterac Valley. av_creatures.sql and av_yeti_caves.sql put the spawns that depend on the key in two
    // spawn groups; av.sql keeps copies of the conditions and drops of the quests from before patch 1.10.
    static void ApplyAlteracValleySettings()
    {
        DatabaseFeature feature;
        feature.noun = "Alterac Valley";
        AddColumns(feature.columns, { "spawn_group_template" }, { "groupId", "groupFlags" });
        AddColumns(feature.columns, { "conditions", "ipp_av_era_conditions" }, { "SourceTypeOrReferenceId", "SourceGroup", "SourceEntry", "SourceId", "ElseGroup",
            "ConditionTypeOrReference", "ConditionTarget", "ConditionValue1", "ConditionValue2", "ConditionValue3", "NegativeCondition", "ErrorType",
            "ErrorTextId", "ScriptName", "Comment" });
        AddColumns(feature.columns, { "player_loot_template", "ipp_av_era_player_loot" }, { "Entry", "Item", "Reference", "Chance", "QuestRequired",
            "LootMode", "GroupId", "MinCount", "MaxCount", "Comment" });
        AddColumns(feature.columns, { "disables" }, { "sourceType", "entry", "comment" });
        if (MissingColumns(feature, feature.columns))
            return;

        bool const era = sIndividualProgression->AlteracValleyEraActive();
        uint32 const active = 0;
        uint32 const inactive = SPAWNGROUP_FLAG_MANUAL_SPAWN;
        // Korrak's quests, which AzerothCore disables, and the racial trophies
        std::string const quests = "7181, 7202, 7381, 7382, 7361, 7362, 7363, 7364, 7365, 7366, 7401, 7402, 7421, 7422, 7423, 7424, 7425, 7426, 7427, 7428";

        // Named, because the copies keep their columns when an AzerothCore update adds one
        std::string const conditionColumns = "`SourceTypeOrReferenceId`, `SourceGroup`, `SourceEntry`, `SourceId`, `ElseGroup`, `ConditionTypeOrReference`, "
            "`ConditionTarget`, `ConditionValue1`, `ConditionValue2`, `ConditionValue3`, `NegativeCondition`, `ErrorType`, `ErrorTextId`, `ScriptName`, `Comment`";
        std::string const lootColumns = "`Entry`, `Item`, `Reference`, `Chance`, `QuestRequired`, `LootMode`, `GroupId`, `MinCount`, `MaxCount`, `Comment`";

        auto trans = WorldDatabase.BeginTransaction();
        trans->Append("UPDATE `spawn_group_template` SET `groupFlags` = {} WHERE `groupId` = 3001", era ? active : inactive);
        trans->Append("UPDATE `spawn_group_template` SET `groupFlags` = {} WHERE `groupId` = 3002", era ? inactive : active);
        if (era)
        {
            trans->Append("DELETE FROM `disables` WHERE `sourceType` = 1 AND `entry` IN ({})", quests);
            trans->Append("REPLACE INTO `conditions` ({0}) SELECT {0} FROM `ipp_av_era_conditions`", conditionColumns);
            trans->Append("REPLACE INTO `player_loot_template` ({0}) SELECT {0} FROM `ipp_av_era_player_loot`", lootColumns);
        }
        else
        {
            trans->Append("REPLACE INTO `disables` (`sourceType`, `entry`, `comment`) SELECT 1, `ID`, 'Deprecated quest' FROM `quest_template` WHERE `ID` IN ({})", quests);
            trans->Append("DELETE c FROM `conditions` c JOIN `ipp_av_era_conditions` e USING (`SourceTypeOrReferenceId`, `SourceGroup`, `SourceEntry`, `SourceId`, "
                "`ElseGroup`, `ConditionTypeOrReference`, `ConditionTarget`, `ConditionValue1`, `ConditionValue2`, `ConditionValue3`)");
            trans->Append("DELETE p FROM `player_loot_template` p JOIN `ipp_av_era_player_loot` e USING (`Entry`, `Item`)");
        }
        WorldDatabase.DirectCommitTransaction(trans);

        // A failed transaction is only logged. The drops are checked too, because the flags can be right from the last start.
        QueryResult result = WorldDatabase.Query("SELECT COUNT(*) FROM `spawn_group_template` WHERE ((`groupId` = 3001 AND `groupFlags` = {}) OR (`groupId` = 3002 AND `groupFlags` = {})) "
            "AND (SELECT COUNT(*) FROM `player_loot_template` p JOIN `ipp_av_era_player_loot` e USING (`Entry`, `Item`)) = {}",
            era ? active : inactive, era ? inactive : active, era ? "(SELECT COUNT(*) FROM `ipp_av_era_player_loot`)" : "0");
        if (!result || (*result)[0].Get<uint64>() != 2)
        {
            LOG_ERROR("module", "IndividualProgression: writing the Alterac Valley data failed, see the SQL errors above");
            return;
        }

        LOG_INFO("module", "IndividualProgression: Alterac Valley 51-60 set to patch {}", era ? "1.12" : "3.3.5");
    }

public:
    IndividualPlayerProgression_WorldScript() : WorldScript("IndividualProgression_WorldScript") { }

    void OnBeforeConfigLoad(bool /*reload*/) override
    {
        LoadConfig();
        LoadXpValues();
    }

    void OnAfterConfigLoad(bool reload) override
    {
        ApplyMountSettings();
        ApplyAhnQirajQuestSettings();

        // The core tables are already loaded on a config reload; the new state takes effect at the next start.
        if (!reload)
        {
            ApplyPetDatabaseSettings();

            static DatabaseFeature const professions = BuildProfessionFeature();
            ApplyDatabaseFeature(professions, sIndividualProgression->ProfessionsActive());

            ApplyAlteracValleySettings();
        }

        if (sIndividualProgression->simpleConfigOverride)
        {
            sWorld->setIntConfig(CONFIG_WATER_BREATH_TIMER, 60000);
            sWorld->setBoolConfig(CONFIG_LOW_LEVEL_REGEN_BOOST, false);
            sWorld->setBoolConfig(CONFIG_DBC_ENFORCE_ITEM_ATTRIBUTES, false);
        }

        if (sIndividualProgression->MaxMonsterSight)
            sWorld->setFloatConfig(CONFIG_SIGHT_MONSTER, 80.0f);
        
        if (sIndividualProgression->DisableRDF)
            sWorld->setIntConfig(CONFIG_LFG_OPTIONSMASK, 4);

        if (sIndividualProgression->DisableQuestMarkers)
        {
            sWorld->setBoolConfig(CONFIG_OBJECT_QUEST_MARKERS, false);
            sWorld->setBoolConfig(CONFIG_OBJECT_SPARKLES, false);
        }
    }
};

// Add all scripts in one
void AddSC_mod_individual_progression()
{
    new IndividualPlayerProgression_WorldScript();
}
