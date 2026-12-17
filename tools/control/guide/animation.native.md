## See a clip run
<!-- keywords: play, watch animation, step, screenshot, see the clip, stop -->

play() starts the game from the scene being edited, with the clips that started when their components were attached. step(frames=30) lets time pass; then read what the clip wrote: scene_get on the animated field gives its value now, screenshot() the picture. stop() brings the scene back as it was, so the fields have their edited values again. Do this only when `status` says `Edit`: when it says `Play` the person is playing.
