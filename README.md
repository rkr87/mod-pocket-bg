# mod-pocket-bg

An AzerothCore module for [mod-playerbots](https://github.com/liyunfan1223/mod-playerbots) that turns a bot into a personal healer in battlegrounds and arenas.

You keep a bot on a leash: it follows you, heals you, and ignores battleground objectives. You cap the flags; it keeps you alive.

## What it does

While pocket mode is on and you are in a battleground or arena, the bot:

- follows you
- heals and cures **you**, **itself**, and **other pocket bots** — nobody else
- ignores every battleground objective (no capping, capturing or defending)
- ignores the rest of the group: no heals, cures, buffs or resurrections for them
- whispers you when something is actually wrong, e.g. it cannot reach you

Outside a battleground it behaves like a normal bot — tank healing and party curing work as usual.

The setting is stored per character, along with the player who set it, so it survives relogs, restarts and battleground entry/exit until you turn it off.

## Requirements

- AzerothCore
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

4. Restart the server. The table `mod_pocket_bg` is created automatically in the characters database on first start.

## Use

```
.pocket on            pocket mode on for every bot in your party
.pocket on <name>     pocket mode on for one bot
.pocket off <name>    pocket mode off
.pocket               list your own bots that have it on
```

Then queue for a battleground. When the battleground ends, the bot goes back to normal automatically.

## Configuration

All settings are optional — the defaults work with no config file. See `conf/pocket_bg.conf.dist` for the full list.

| Option | Default | What it does |
|---|---|---|
| `PocketBg.FollowMaxDistance` | `30` | Outer edge of the follow band, in yards |
| `PocketBg.FollowMinDistance` | `8` | Inner edge of the follow band |
| `PocketBg.IgnoreOtherPartyMembers` | `1` | Treat the rest of the group as not grouped |
| `PocketBg.RestrictDispelsToMaster` | `1` | Cure only you, itself and other pocket bots |
| `PocketBg.DismountToHeal` | `1` | Get off the mount when in range and you are fighting |
| `PocketBg.ReportIssues` | `1` | Whisper you when something is wrong |

## Two bots

Both bots heal and cure each other as well as you. Both must be in your group, and in the **same raid subgroup** — that is a playerbots limitation, not a setting.

## Troubleshooting

`.pocket debug <name>` prints why a bot is or is not behaving: which battleground it thinks it is in, distance to you, whether it is mounted, and whether it can reach you.

If the bot stands still and does nothing, check that you are in the **same subgroup** as it in a raid or battleground raid. It will warn you in chat when this is the problem.

## Licence

GNU AGPL v3, matching AzerothCore.
