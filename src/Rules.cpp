#include "Rules.h"

namespace SH
{
	namespace
	{
		bool Listed(const std::vector<FormRef>& a_list, const FormRef& a_form)
		{
			return std::ranges::any_of(a_list, [&](const FormRef& r) { return r.Is(a_form.plugin, a_form.id); });
		}

		// BodyGen matches a form-id line on the NPC record or any template up its chain.
		bool AnyListed(const std::vector<FormRef>& a_list, const std::vector<FormRef>& a_forms)
		{
			return std::ranges::any_of(a_forms, [&](const FormRef& f) { return Listed(a_list, f); });
		}

		bool ListedName(const std::vector<std::string>& a_list, std::string_view a_name)
		{
			return std::ranges::any_of(a_list, [&](const std::string& s) { return IEquals(s, a_name); });
		}

		// One of several presets, always the same one for the same person: OBody draws at random and
		// keeps the draw in its registry; this draws from the reference id, so the draw needs no
		// memory to be the same next time -- the co-save still records it (S-25). Back to random draws
		// again (S-60): the salt its presses left moves the draw, and salt 0 is exactly the draw by id.
		std::string Pick(const std::vector<std::string>& a_presets, std::uint32_t a_seed, std::uint32_t a_salt)
		{
			if (a_presets.empty()) {
				return {};
			}
			// splitmix32-style mix, so neighbouring ids do not all land on the same entry
			std::uint32_t x = a_seed + 0x9E3779B9u * (a_salt + 1);
			x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
			x = (x ^ (x >> 13)) * 0xC2B2AE35u;
			x ^= x >> 16;
			return a_presets[x % a_presets.size()];
		}

		// S-109: a pool without the presets the player never wants given at random -- the pool as it is if that
		// would leave nothing (every preset of it left out is a config mistake, not a reason to give nobody a body).
		std::vector<std::string> Random(const Catalog& a_catalog, const std::vector<std::string>& a_pool)
		{
			if (a_catalog.notRandom.empty()) {
				return a_pool;
			}
			std::vector<std::string> out;
			for (const auto& p : a_pool) {
				if (!a_catalog.NotRandom(p)) {
					out.push_back(p);
				}
			}
			return out.empty() ? a_pool : out;
		}

		// S-99: whether this person is one of the share who draw from the player's own presets -- from the id and
		// the salt like Pick, with another key, so who is in the share says nothing about which preset they draw.
		bool InShare(std::uint32_t a_seed, std::uint32_t a_salt, int a_share)
		{
			if (a_share <= 0) {
				return false;
			}
			if (a_share >= 100) {
				return true;
			}
			std::uint32_t x = (a_seed ^ 0x5157C0DEu) + 0x7F4A7C15u * (a_salt + 1);
			x = (x ^ (x >> 15)) * 0x2C1B3C6Du;
			x = (x ^ (x >> 12)) * 0x297A2D39u;
			x ^= x >> 15;
			return static_cast<int>(x % 100u) < a_share;
		}

		// S-99: a draw from the player's own presets of this sex (S-76, read at game start), or none when the share
		// passes them by or there are none.
		std::optional<Verdict> OwnDraw(const Catalog& a_catalog, const ActorFacts& a_actor, int a_share)
		{
			if (!InShare(a_actor.seed, a_actor.salt, a_share)) {
				return std::nullopt;
			}
			std::vector<std::string> own;
			for (const auto& p : a_catalog.presets) {
				if (p.installed && p.female == a_actor.female && !a_catalog.NotRandom(p.name)) {
					own.push_back(p.name);
				}
			}
			if (own.empty()) {
				return std::nullopt;
			}
			auto preset = Pick(own, a_actor.seed, a_actor.salt);
			auto why = std::format("one of the {}% given your own presets (S-99) -> {}", a_share, preset);
			return Verdict{ Tier::kFaction, std::move(preset), std::move(own), std::move(why) };
		}
	}

	std::string_view TierName(Tier a_tier)
	{
		switch (a_tier) {
		case Tier::kNone:
			return "none"sv;
		case Tier::kNameBlacklist:
			return "blacklisted by name"sv;
		case Tier::kName:
			return "npc (by name)"sv;
		case Tier::kFaction:
			return "faction"sv;
		}
		return "?"sv;
	}

	Verdict Decide(const Catalog& a_catalog, const ActorFacts& a_actor, bool a_factionPools, int a_ownShare)
	{
		const int sex = a_actor.female ? 1 : 0;

		// Races Silhouette does not distribute to are not ours at all (S-11 distributeRaces).
		if (!ListedName(a_catalog.races, a_actor.race)) {
			return { Tier::kNone, {}, {}, std::format("race {} is not distributed", a_actor.race) };
		}

		// 1. per-NPC blacklist -- by form id BodyGen already keeps them bare; by name is ours.
		if (AnyListed(a_catalog.blacklistedNpcsFormID, a_actor.bases)) {
			return { Tier::kNone, {}, {}, "blacklisted by form id (BodyGen keeps them bare)", true };
		}
		if (!a_actor.baseName.empty() && ListedName(a_catalog.blacklistedNpcNames, a_actor.baseName)) {
			return { Tier::kNameBlacklist, {}, {}, std::format("\"{}\" is blacklisted by name", a_actor.baseName), true };
		}

		// 2. per-NPC preset -- by form id BodyGen already did it; by name is ours.
		if (AnyListed(a_catalog.npcFormIDRules[sex], a_actor.bases)) {
			return { Tier::kNone, {}, {}, "has a per-NPC preset by form id (BodyGen's)", false, true };
		}
		if (!a_actor.baseName.empty()) {
			for (const auto& rule : a_catalog.nameRules) {
				if (rule.female == a_actor.female && IEquals(rule.name, a_actor.baseName)) {
					auto preset = Pick(rule.presets, a_actor.seed, a_actor.salt);
					return { Tier::kName, preset, rule.presets, std::format("npc rule \"{}\" -> {}", rule.name, preset) };
				}
			}
		}

		// 3. plugin and race blacklists outrank a faction: BodyGen keeps those bare.
		if (ListedName(a_catalog.blacklistedPlugins[sex], a_actor.originPlugin)) {
			return { Tier::kNone, {}, {}, std::format("plugin {} is blacklisted (BodyGen keeps them bare)", a_actor.originPlugin), true };
		}
		if (ListedName(a_catalog.blacklistedRaces[sex], a_actor.race)) {
			return { Tier::kNone, {}, {}, std::format("race {} is blacklisted (BodyGen keeps them bare)", a_actor.race), true };
		}

		// S-99: the share of everyone below who draw from the player's own presets. A user's own faction rule is
		// theirs and still wins; Silhouette's faction pools, the random pool and BodyGen's roll give way.
		const auto own = OwnDraw(a_catalog, a_actor, a_ownShare);

		// 4. faction -- the first rule, in the config's order, whose faction the NPC record carries.
		for (const auto& rule : a_catalog.factionRules) {
			if (rule.pool && !a_factionPools) {
				continue;  // switched off in MCM (S-73): the faction is drawn from the random pool
			}
			if (rule.female == a_actor.female && Listed(a_actor.factions, rule.faction)) {
				if (rule.pool && own) {
					return *own;
				}
				// Silhouette's own pools are random draws (S-109); a user's rule gives what it names.
				auto options = rule.pool ? Random(a_catalog, rule.presets) : rule.presets;
				auto preset = Pick(options, a_actor.seed, a_actor.salt);
				return { Tier::kFaction, preset, std::move(options), std::format("faction {} -> {}", rule.editorID, preset) };
			}
		}

		// 4b. S-86: a race BodyGen cannot reach draws from its own pool, as a faction's rule does.
		for (const auto& pool : a_catalog.racePools) {
			if (pool.female == a_actor.female && IEquals(pool.race, a_actor.race)) {
				auto options = Random(a_catalog, pool.presets);
				auto preset = Pick(options, a_actor.seed, a_actor.salt);
				return { Tier::kFaction, preset, std::move(options), std::format("race {} draws from its own pool (S-86) -> {}", pool.race, preset) };
			}
		}

		// 4c. S-91: a race the config added after the generator ran has no BodyGen line: it draws from the random
		// pool the line would have given it, the same bodies at the same weights.
		if (own) {
			return *own;
		}
		if (ListedName(a_catalog.runtimeRaces, a_actor.race) && !a_catalog.randomPool[sex].empty()) {
			auto options = Random(a_catalog, a_catalog.randomPool[sex]);
			auto preset = Pick(options, a_actor.seed, a_actor.salt);
			return { Tier::kFaction, preset, std::move(options),
				std::format("race {} is in the config, not in this build: the random pool (S-91) -> {}", a_actor.race, preset) };
		}

		// 5. plugin, race, random: BodyGen's -- unless its roll landed on a preset the player never wants given at
		// random (S-109): BodyGen's files are the generator's and cannot learn the config's list in game, so the
		// plugin draws them another from the random pool. What it draws is a Silhouette body like a pool's.
		if (!a_actor.rolled.empty() && a_catalog.NotRandom(a_actor.rolled) && !a_catalog.randomPool[sex].empty()) {
			auto options = Random(a_catalog, a_catalog.randomPool[sex]);
			if (!a_catalog.NotRandom(options.front())) {
				auto preset = Pick(options, a_actor.seed, a_actor.salt);
				return { Tier::kFaction, preset, std::move(options),
					std::format("BodyGen gave them {}, which is never given at random (S-109) -> {}", a_actor.rolled, preset) };
			}
		}
		return { Tier::kNone, {}, {}, "no runtime rule applies (BodyGen's roll stands)", false, true };
	}
}
