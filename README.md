# mod-pocket-bg

An AzerothCore module for [mod-playerbots](https://github.com/liyunfan1223/mod-playerbots)
that turns a bot into a personal healer in battlegrounds and arenas.

You keep a bot on a leash: it follows you, heals you, and ignores battleground
objectives. You cap the flags; it keeps you alive.

## What it does

While pocket mode is on and you are in a battleground or arena, the bot:

- follows you
- heals and cures **you**, **itself**, and **other pocket bots** — nobody else
- ignores every battleground objective (no capping, capturing or defending)
- ignores the rest of the group: no heals, cures, buffs or resurrections for them
- whispers you when something is actually wrong, e.g. it cannot reach you

Outside a battleground it behaves like a normal bot — tank healing and party
curing work as usual.

The setting is stored per character, along with the player who set it, so it
survives relogs, restarts and battleground entry/exit until you turn it off.
`.pocket` only ever shows your own bots.

## Requirements

- AzerothCore (current master)
- mod-playerbots

## Install

1. Put this folder in `modules/`:

   ```
   <azerothcore>/modules/mod-pocket-bg
   ```

   The folder name must stay `mod-pocket-bg`.

2. Copy the config (Linux — the path is `configs/modules/` on Windows):

   ```
   cp modules/mod-pocket-bg/conf/pocket_bg.conf.dist etc/modules/pocket_bg.conf
   ```

   The config is optional; the module works without it.

3. Re-run CMake and rebuild.

4. Restart the server. The table `mod_pocket_bg` is created automatically in the
   characters database on first start.

## Use

```
.pocket on            pocket mode on for every bot in your party
.pocket on <name>     pocket mode on for one bot
.pocket off <name>    pocket mode off
.pocket               list your own bots that have it on
```

Then queue for a battleground. When the battleground ends, the bot goes back to
normal automatically.

## Upgrading from a build without `owner_guid`

If `mod_pocket_bg` already exists on your characters database from an earlier
build, either let the module add the column itself on startup, or run:

```
sql/characters/upgrade_owner_guid.sql
```

against your **characters** database. Use the SQL if the server's database user
has no `ALTER` rights.

Bots armed before ownership was tracked are cleared either way, so re-run
`.pocket on` for them once.

## Configuration

All settings are optional — the defaults work with no config file. See
`conf/pocket_bg.conf.dist` for the full list.

The ones people change:

| Option | Default | What it does |
|---|---|---|
| `PocketBg.FollowMaxDistance` | `30` | Outer edge of the follow band, in yards |
| `PocketBg.FollowMinDistance` | `8` | Inner edge of the follow band |
| `PocketBg.IgnoreOtherPartyMembers` | `1` | Treat the rest of the group as not grouped |
| `PocketBg.RestrictDispelsToMaster` | `1` | Cure only you, itself and other pocket bots |
| `PocketBg.DismountToHeal` | `1` | Get off the mount when in range and you are fighting |
| `PocketBg.ReportIssues` | `1` | Whisper you when something is wrong |

## Two bots

Both bots heal and cure each other as well as you. Both must be in your group,
and in the **same raid subgroup** — that is a playerbots limitation, not a
setting.

## Troubleshooting

`.pocket debug <name>` prints why a bot is or is not behaving: which battleground
it thinks it is in, distance to you, whether it is mounted, and whether it can
reach you.

If the bot stands still and does nothing, check that you are in the **same
subgroup** as it in a raid or battleground raid. It will warn you in chat when
this is the problem.

## Files

| File | Purpose |
|---|---|
| `src/PocketBg.cpp` | main logic, commands, persistence |
| `src/PocketAi.cpp` | follows the master |
| `src/PocketDispel.cpp` | cure targeting |
| `src/PocketPartyFilter.cpp` | ignores other group members |
| `src/PocketDebuffs.cpp` | never-cleanse list, Hand of Freedom preference |
| `src/PocketIssues.cpp` | problem whispers |
| `src/PocketMount.cpp` | mount state, ground recovery |
| `src/PocketDiag.cpp` | `.pocket debug` |
| `conf/pocket_bg.conf.dist` | configuration |
| `sql/characters/upgrade_owner_guid.sql` | one-time upgrade for pre-existing installs |

## Licence

GNU AGPL v3, matching AzerothCore.
