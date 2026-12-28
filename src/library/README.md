# library

The user's songs and their stems (see `docs/DESIGN.md`, Storage). Everything here runs on
the import worker, never on the audio thread. SQLite and JUCE are used here only, and never
appear in this module's public headers.

| File | What it is |
| --- | --- |
| `library_db.h/.cpp` | `LibraryDb`: the SQLite database (`songs`, `stems`, `model_versions`, beats, key, fixes in `user_overrides` + `user_sections` + `user_roles`, `section_sets` + `sections`, `stem_features`, `stem_roles`), schema version in `PRAGMA user_version`, step-by-step upgrades. One thread only. |
| `model_files.h/.cpp` | `missingModels`: what adding a song needs and is not there; `hasSectionModels` (optional). |
| `overrides.h/.cpp` | Manual fixes (Beat 1, half or double tempo, key, sections) put on top of what was detected. Pure. |
| `role.h` | `Role` (groove, low end, lead, texture): the job a stem does in a mix; `roleKey` (stored name), `roleLabel` (UI), `roleFromKey`. |
| `pad_wave.h/.cpp` | The small waveform on a pad, from the stored features. Pure. |
| `song_list.h/.cpp` | Which songs match a search, in which order and groups (date, name, tempo, key, match with the main song). Pure. |
| `roles.h/.cpp` | `suggestRoles`: a role per stem from its type, plus the lead of an instrumental (the melodic stem carrying the mids); `rolesSuggested`, `kRoleRuleVersion`. |
| `stem_cache.h/.cpp` | `hashAudio` (SHA-256 of the decoded audio), `writeStems` (16-bit FLAC in `stems/<hash>/`, quieter + stored gain when a stem would clip), `writeSixStems` (other_6s, guitar, piano), `stemsUsable` (the 4- or 6-stem set), `deleteStemFolder` (set aside, then deleted) + `sweepDeletedStems` (leftovers, at start). |
| `fit_part.h/.cpp` | `fitPart` / `fitMaster`: a song's stem and section (or whole song) as the fit score sees it: tempo and key with manual fixes, the stem's features over that range. |
| `suggestions.h/.cpp` | `suggest`: the library's best parts for a mix by fit score, one per stem (its best section), stems already playing left out. |
| `library.h/.cpp` | `Library`: import queue and worker; `splitInSix` (opt-in 6-stem split of a ready song) and `remove` (deletes a song, never its original file), on the same worker. Known file -> ready without decoding; known audio -> ready; else split, save, record. Talks to the UI through SPSC queues and atomics. |

Cache folder (default `%LOCALAPPDATA%\Sinter`): `library.db` and `stems/<hash>/{vocals,drums,bass,other}.flac`
(+ `guitar.flac`, `piano.flac`, `other_6s.flac` for a song split in 6).
Stems made by another `kStemModelVersion` are split again on the next import; beats, key and
sections from another model version are found again. Sections are stored in seconds as found and
put on the bar grid (the beats with their manual fixes) when read, so a Beat 1 fix moves them too.
