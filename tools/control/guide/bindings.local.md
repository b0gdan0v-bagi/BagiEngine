## Seeing it work

Run the app (launch_app, or play() in an editor), press the button with ui_click, step, then look:

- log_since shows a refused document and a rule whose object is not there.
- batch(calls=[{"method": "bindings_state"}]) answers for each document how often every binding ran or was skipped, and the state of every machine.
- In a data-only app call_method(root="app", method="ShowSceneNamed", arguments={"name": "Level"}) shows a scene without a button.
