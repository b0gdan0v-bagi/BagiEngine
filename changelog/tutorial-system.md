# Tutorials in data: guided steps, a pointer at an element, allowed input, progress in the save

- Version: 0.33.7
- Entry: tutorial-system
- Date: 2026-12-02
- Bump: patch

## Added
- `BECore/Tutorial/`: a tutorial as an XML document (`TutorialLibrary`) of steps with start and done conditions (formulas over the game's values or named events), a text from the string table, branches and a fixed situation asked of the game (`ITutorialHost`); `TutorialRunner` plays it.
- `TutorialOverlayComponent` and `assets/ui/tutorial.ui.xml`: the step on the screen, with a dim around its target, an arrow and a plate with Next and Skip. A step may take input on its target only; a target that is missing blocks nothing.
- `TutorialProgress`: shown once, skip and replay, kept in a save slot.
- `CoreManager::GetTutorials()` and control methods for the tutorial a game attaches to it; they tell the current step, its target on the screen and its allowed input.
- `BagiDemo --tutorial` and the guide page `docs/guide/tutorial.md`.
