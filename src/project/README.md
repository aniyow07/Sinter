# project

Saved projects: a mix that refers to songs of the shared library by the SHA-256 of their audio,
never copying them. UI thread only; knows nothing about the mixer or the database.

| File | What it is |
| --- | --- |
| `project.h/.cpp` | `Project`: the master song, the slots and the mix settings; `toJson` / `fromJson` (with a format version). |
| `project_store.h/.cpp` | `ProjectStore`: the folder of project files (`Documents\Sinter`): list, create, load, save, rename, remove (to the recycle bin). Saves replace the file in one step, so a crash never leaves half a file. |
