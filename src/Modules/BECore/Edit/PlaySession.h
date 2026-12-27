#pragma once

#include <BECore/Application/RunMode.h>
#include <BECore/Audio/AudioSettings.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    class SceneManager;

    /// Edit: the scenes are edited and the game does not run. Play: it runs
    CORE_ENUM(PlayState, uint8_t, Edit, Play)

    /// What starts and stops the game for a PlaySession: AppManager, which BECore cannot know
    class IPlayHost {
    public:
        IPlayHost() = default;
        IPlayHost(const IPlayHost&) = delete;
        IPlayHost& operator=(const IPlayHost&) = delete;
        virtual ~IPlayHost() = default;

        /// The scenes are captured and the session says Play: the game starts
        virtual void StartPlay() = 0;

        /// The session says Edit and the scenes still hold what the Play did to them: the game stops, and they are restored after
        virtual void StopPlay() = 0;

        /// The scenes are restored, the one active at Play included: a host whose choice changed during the Play shows its own
        virtual void ScenesRestored() {}
    };

    /**
     * @brief Whether the game runs or its scenes are edited, and the way from one to the other. `CoreManager::GetPlaySession()`. Main thread only
     *
     * A session starts in Play with nothing to go back to: a game that never meets an editor runs as it is. BeginEditing() makes it an editor's. Play() and
     * Stop() remove and make objects of the scenes, so they are called between the parts of a frame, never while a scene updates or draws and never from a
     * widget's own call, which asks with RequestPlay() / RequestStop(). The contract: `CLAUDE.md` of this folder, "Play session".
     */
    class PlaySession {
    public:
        /// Null takes the host away. The host outlives its stay here
        void SetHost(IPlayHost* host) {
            _host = host;
        }

        [[nodiscard]] PlayState GetState() const {
            return _state;
        }

        [[nodiscard]] bool IsEditing() const {
            return _state == PlayState::Edit;
        }

        /// To Edit from the Play a session starts in, at start-up. A Play that Play() began ends with Stop() instead
        void BeginEditing();

        /**
         * @brief From Edit: sends ScenesWillCaptureEvent, captures the loaded scenes, opens a trial of the scene history, says Play and starts the host. Nothing while playing
         *
         * @param fromEditor An editor asked for it, so the scene cannot be saved until Stop()
         * @param saves The values of `bagi.store` the game reads and writes until Stop(). On the test values the audio levels are put back by Stop() too
         */
        void Play(bool fromEditor, ScriptStoreSide saves = ScriptStoreSide::Person);

        /// Ends a Play that Play() began: stops the game and brings the scenes back as they were. The store is asked back to the person's values, and the
        /// audio levels of a Play on the test values are the ones it started with. Nothing for any other state
        void Stop();

        /**
         * @brief Starts a running game over while the session stays in Play: what a Stop() ends is ended and the scenes come back as @p runStart
         *
         * The edits of the run in the scene history go with it, and what the session captured at Play() stays for its Stop(). Nothing unless playing.
         * Called between the parts of a frame, as Stop().
         *
         * @param runStart The host's capture of the scenes when its game started
         */
        void RestartRun(const SceneStateSnapshot& runStart);

        /**
         * @brief RestartRun() with the scenes brought back by @p restore, called between the two events with everything a game left already ended
         *
         * @param restore Answers false when not all of it came back, which leaves the history marked changed outside
         * @return false when nothing is playing, and then @p restore is not called
         */
        bool RestartRunWith(FunctionRef<bool(SceneManager& scenes)> restore);

        /// Inside Stop(). A ScenesWillRestoreEvent sent at another time replaces objects with no Stop: the session and its snapshot go on
        [[nodiscard]] bool IsStopping() const {
            return _stopping;
        }

        /// Inside RestartRun(): the replaced objects and what was done to them are thrown away, as by a Stop, and the Play goes on
        [[nodiscard]] bool IsRestarting() const {
            return _restarting;
        }

        /// Play() at the next ApplyRequests(); the latest request wins
        void RequestPlay(ScriptStoreSide saves = ScriptStoreSide::Person) {
            _requested = PlayState::Play;
            _requestedSaves = saves;
        }

        /// Stop() at the next ApplyRequests(); the latest request wins
        void RequestStop() {
            _requested = PlayState::Edit;
        }

        /**
         * @brief Does what was requested, then follows the run mode: the Play mode plays what is edited, and a Play that the editor shows cannot be saved
         *
         * Once a frame, at a point where scenes may be replaced.
         */
        void ApplyRequests(RunMode mode);

        /// From a Play that an editor started or showed until its Stop() is done: the scenes hold what a game did, which no file may get
        [[nodiscard]] bool IsSaveBlocked() const {
            return _snapshot.has_value() && _shownByEditor;
        }

        /// Whether the input of the window stays away from the game: while editing and while paused
        [[nodiscard]] bool DropsGameInput() const;

        /// Back to a new session, with no host: nothing is stopped or restored. For the test environment
        void Reset();

    private:
        IPlayHost* _host = nullptr;
        Optional<SceneStateSnapshot> _snapshot;  // holds a value from a Play() until its Stop() is done
        Optional<PlayState> _requested;
        Optional<AudioSettings> _levelsAtTestPlay;                  // of a Play on the test values, until its Stop()
        Optional<QualityLevel> _qualityAtPlay;                      // of a Play, until its Stop()
        ScriptStoreSide _requestedSaves = ScriptStoreSide::Person;  // of a requested Play
        PlayState _state = PlayState::Play;
        bool _shownByEditor = false;
        bool _stopping = false;  // inside Stop(), whose events and host must not start or end another Play
        bool _restarting = false;
    };

}  // namespace BECore
