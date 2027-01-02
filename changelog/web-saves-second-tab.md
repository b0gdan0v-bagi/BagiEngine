# A second browser tab no longer overwrites the saves of the first

- Version: 1.131.0
- Entry: web-saves-second-tab
- Date: 2027-01-02
- Bump: minor

## Added
- `IsSaveStorageHeldByAnotherTab()` (`BECore/Save/SaveStorage.h`): whether this run does not keep its saves because another tab of the page holds the save folder. Always false on a desktop build. The engine shows no words; the app says it.

## Changed
- Browser builds: the first tab of a page holds a Web Lock on the save folder and alone writes it. Another tab loads the stored files but never writes them, `GetSaveStorageState()` answers `NotRemembered` there, and it stays so until the tab is reloaded after the first one is gone. A browser without `navigator.locks` behaves as before.
- `GetSaveStorageState()` can turn to `NotRemembered` after the start, when a page comes back from the back/forward cache without its lock.
- The edit layer of an editor page takes no lock and behaves as before.
