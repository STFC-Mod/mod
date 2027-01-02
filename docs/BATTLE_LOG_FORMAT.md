# Saved battle log format

With `[local_export] battlelogs` on, the mod saves each battle as
`<folder>/<account>/battles/<battle id>.json`. This page describes that file for parsers.

- `<folder>` is the `folder` setting, or `exports` beside the settings file.
- `<account>` is 16 hex digits made from the player's id, so each account has its own folder.
- Battle ids rise with time. `id >> 23` is the battle's time in milliseconds since 2016-02-01 UTC.
- A file appears under its name only once it is complete. It is written again if the contents of its chests arrive later.

The game server sends a battle as the protobuf message `JournalResponse`
([schema](../src/mod/game/proto/Digit.PrimeServer.Models.proto)). The mod writes that message as protobuf JSON,
the standard mapping protoc and every protobuf library implement. A parser can read it with plain JSON, or decode
it into generated classes with any protobuf JSON parser.

This is not the JSON that sync targets receive. Sync rebuilds the shape of the JSON the server sent before
2026-11-19, with snake_case keys, and keeps doing so. A parser for one does not read the other.

## The document

```json
{
  "schema_version": 4,
  "journal_format": "pb-json-1",
  "mod_version": "1.1.9.2",
  "source": "server_journal",
  "journal_id": "2872239108398048434",
  "journal": { "id": "2872239108398048434", "battleTime": "2026-05-11T05:54:30Z", "battleLog": ["-96", "5.0"] },
  "inventory_chests": { "77": { "type": 2, "commonParams": { "refId": "77", "id": "0" }, "chestParams": {} } }
}
```

| Key | Holds |
| --- | --- |
| `schema_version` | `4`. Check it first. Earlier numbers were only used by test builds. |
| `journal_format` | `pb-json-1`: `journal` is a `JournalResponse` in protobuf JSON. |
| `journal_id` | The battle id, as a string. |
| `journal` | The battle. |
| `inventory_chests` | The chests the battle gave, by `refId`, as `InventoryItem` messages. See [Chests](#chests). |

## Reading `pb-json-1`

The keys are the schema's field names, which are already lowerCamelCase: `initiatorFleetData`, `battleLog`.
Values follow the protobuf JSON mapping:

| Field type | JSON |
| --- | --- |
| `int64`, `uint64`, `sint64`, `fixed64`, `sfixed64` | String: `"2872239108398048434"`. JavaScript numbers lose ids this large. |
| Other integers | Number. |
| Enums | Their number, such as `2`. Names are in the schema. |
| `float`, `double` | Number in its shortest form (`1.1`), or `"NaN"`, `"Infinity"`, `"-Infinity"`. |
| `bool`, `string` | As is. |
| `bytes` | Base64. |
| `google.protobuf.Timestamp` | RFC 3339 in UTC: `"2026-05-11T05:54:30Z"`, with 3, 6 or 9 fractional digits when the time has them. |
| Wrappers such as `Int64Value` | Their value, typed as above. |
| `map<K, V>` | Object. Keys are text, `int64` keys included: `{"-5": "100"}`. |
| `repeated` | Array. |

Presence follows the schema:

- Scalars, repeated fields and maps are always written. A value the server left out reads as its zero: `0`, `"0"`,
  `false`, `""`, `[]` or `{}`. proto3 cannot tell a zero from a missing value.
- A message field is written only when the server sent it. Test for the key, not for `null`.
- Of a `oneof`, only the member the server set is written. `InventoryItem` has `chestParams` or `resourceParams`.

`battleLog` stays an array of strings, as the server sends it: each element is one number in Python's text form,
such as `"-96"`, `"1.2000000000000002"` or `"5.0"`.

A field the game adds after the mod's schema was updated is left out of the JSON, and the mod logs its number once.
So is a field the mod cannot read; the rest of the battle is still written.

## Chests

A journal names each chest the battle gave (`journal.chestDrop.chestsGained[].commonParams.refId`) without its
contents. The contents are in the player's inventory while the chest is unclaimed, and `inventory_chests` holds the ones
this battle names, keyed by that `refId`. A chest the mod has not seen in the inventory during the session is missing
from `inventory_chests`.
