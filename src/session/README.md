# session

What the user is working on, without any UI, so any screen can show and change it. UI thread only
(stems are decoded on background threads).

| File | What it is |
| --- | --- |
| `app_settings.h/.cpp` | `AppSettings`: theme, fonts, text size; one JSON file in `%LOCALAPPDATA%\Sinter`. |
| `part_lock.h/.cpp` | How a song's stem follows the master song (`LockPlan`), and loading it as a mixer part. |
| `mix_session.h/.cpp` | `MixSession`: the master song and the slots; play, live swaps and section changes, fit and suggestions, export job, project in and out. |
| `pad_grid.h/.cpp` | The pads (a song times a column): which are lit, and what a press does. Plain functions on `MixSession`. |
| `scene_chain.h/.cpp` | `SceneChain`: plays the kept scenes in order, some bars each, once or round and round (beats only; `MixSession` follows it). |
| `section_memory.h/.cpp` | `SectionMemory`: the section each pad played last, so turning it on again plays that section. |
| `shuffle.h/.cpp` | `Shuffle`: other parts that go together, picked at random from the whole library; the better they fit, the likelier. Locked columns stay. |
| `vocal_end.h/.cpp` | Where a scene lands when it comes in after the vocal: the first bar line where the vocal is quiet, else its loop end. Pure. |
| `project_session.h/.cpp` | `ProjectSession`: the open project: open, new, rename, delete, autosave. |
| `undo_history.h/.cpp` | `UndoHistory`: the states a mix was in (`MixState`), for undo and redo. |
