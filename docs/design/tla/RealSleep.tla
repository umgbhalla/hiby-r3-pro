----------------------------- MODULE RealSleep -----------------------------
(* Real sleep ("mem" into /sys/power/state): let go of the audio, sleep, wake, write the output
   port again, play. A key, a cable or a swapped plug may come at any moment.
   Code: core/services/svc_power.c (rest_tick, suspend_work, suspend_done), core/engine/player.c
   (on_service, on_busy, ctl_service), core/output/output.c (out_route), halo_hiby.cpp (after_sleep).

   Gap: a key or a cable in the first part of the kernel's way down is taken as an ordinary event, and
        the device sleeps all the same. TRUE is how the kernel is (inferred), FALSE leaves it out.
   Mut: mistakes put in on purpose, to see that TLC finds them.
   Time is not counted: a timer may end at any moment after it was set. *)
EXTENDS Naturals, Sequences

CONSTANTS Gap, Mut

VARIABLES
  pc,       \* services: "rest" "ask" "sync" "enter" "asleep" "woke" "resume"
  self,     \* this sleep is the device's own idea, not svc_suspend
  answered, \* svc_audio_released came
  toPl,     \* events for the player's control thread, in order: "rel" "res"
  lent,     \* player.c: nothing may start
  q,        \* engine: orders not done yet, "route" and "play"
  rt,       \* inside out_route: "idle" "quiet1" "port" "quiet2"
  playing, vol,        \* the stream runs; the DAC's volume: "quiet" "set" "max"
  clock,    \* DAC power and audio clock. The kernel cuts them in sleep and never gives them back
  line, stale,         \* line out chosen (full level); the plug was swapped since, and nobody saw it
  dark, stir,          \* screen; svc_activity
  cable,
  keyq,     \* a press that came on the way down and waits in the queue
  slept,    \* the UI has not noticed the sleep yet
  off       \* powered off by the idle timer, which saw the clock jump

vars == <<pc, self, answered, toPl, lent, q, rt, playing, vol, clock, line, stale, dark, stir, cable, keyq, slept, off>>
svc  == <<pc, self, answered>>
aud  == <<playing, vol, clock, line, stale>>
ui   == <<dark, stir, keyq, slept>>

Run == pc \notin {"enter", "asleep"} /\ ~off      \* our threads run

Init == /\ pc = "rest" /\ self = FALSE /\ answered = FALSE /\ toPl = <<>> /\ lent = FALSE /\ q = <<>> /\ rt = "idle"
        /\ playing = FALSE /\ vol = "quiet" /\ clock = TRUE /\ line = FALSE /\ stale = FALSE
        /\ dark = FALSE /\ stir = FALSE /\ cable = FALSE /\ keyq = FALSE /\ slept = FALSE /\ off = FALSE

(* ---- services ---- *)
Busy == ~dark \/ playing \/ q # <<>> \/ rt # "idle"                                   \* on_busy
Tick == /\ Run /\ pc = "rest" /\ stir /\ stir' = FALSE
        /\ UNCHANGED <<svc, toPl, lent, q, rt, aud, dark, keyq, slept, cable, off>>
\* Settled: the 60 s before the next sleep are far more than the UI loop (0.5 s) and the engine need for the last one.
Settled == ~slept /\ ~keyq /\ toPl = <<>> /\ q = <<>> /\ rt = "idle"
Begin(own) == /\ Run /\ pc = "rest" /\ ~cable /\ Settled
              /\ pc' = "ask" /\ self' = own /\ answered' = FALSE /\ toPl' = <<"rel">> /\ lent' = TRUE
              /\ UNCHANGED <<q, rt, aud, ui, cable, off>>
Ask    == ~Busy /\ ~stir /\ Begin(TRUE)                                                \* rest_tick
AskNow == Begin(FALSE)                               \* svc_suspend, also in the middle of a song
Answer == /\ Run /\ pc = "ask" /\ (answered \/ "nowait" \in Mut) /\ pc' = "sync"
          /\ UNCHANGED <<self, answered, toPl, lent, q, rt, aud, ui, cable, off>>
GiveUp == /\ Run /\ pc = "ask" /\ ~answered /\ pc' = "resume"                          \* 5 s are over
          /\ UNCHANGED <<self, answered, toPl, lent, q, rt, aud, ui, cable, off>>
Look == /\ Run /\ pc = "sync"                                                         \* suspend_work
        /\ pc' = IF "nolook" \notin Mut /\ (cable \/ (self /\ (stir \/ Busy))) THEN "resume" ELSE "enter"
        /\ UNCHANGED <<self, answered, toPl, lent, q, rt, aud, ui, cable, off>>
Down == /\ pc = "enter" /\ pc' = "asleep" /\ clock' = FALSE
        /\ UNCHANGED <<self, answered, toPl, lent, q, rt, playing, vol, line, stale, ui, cable, off>>
\* The services thread may run before the worker has said that the sleep is over.
EarlyTick == /\ pc = "woke" /\ "idlejump" \in Mut /\ off' = TRUE
             /\ UNCHANGED <<svc, toPl, lent, q, rt, aud, ui, cable>>
Done == /\ Run /\ pc = "woke" /\ pc' = "resume"                                        \* suspend_done
        /\ IF "keepline" \in Mut THEN UNCHANGED <<line, stale>> ELSE line' = FALSE /\ stale' = FALSE
        /\ UNCHANGED <<self, answered, toPl, lent, q, rt, playing, vol, clock, ui, cable, off>>
Resume == /\ Run /\ pc = "resume" /\ pc' = "rest" /\ toPl' = Append(toPl, "res")                      \* svc_release_over
          /\ lent' = IF "earlylent" \in Mut THEN FALSE ELSE lent
          /\ UNCHANGED <<self, answered, q, rt, aud, ui, cable, off>>

(* ---- player and engine ---- *)
LetGo == /\ Run /\ toPl # <<>> /\ Head(toPl) = "rel" /\ q = <<>> /\ rt = "idle"                              \* ctl_let_go
         /\ toPl' = Tail(toPl) /\ playing' = FALSE /\ vol' = "quiet"
         /\ answered' = (pc = "ask")                       \* late: the number does not match any more
         /\ UNCHANGED <<pc, self, lent, q, rt, clock, line, stale, ui, cable, off>>
Route == /\ Run /\ toPl # <<>> /\ Head(toPl) = "res" /\ toPl' = Tail(toPl) /\ lent' = FALSE                       \* ctl_route(1)
         /\ q' = IF "noroute" \in Mut THEN q ELSE Append(q, "route")
         /\ UNCHANGED <<svc, rt, aud, ui, cable, off>>
Play == /\ Run /\ (~lent \/ "nohold" \in Mut) /\ q \in {<<>>, <<"route">>} /\ ~playing
        /\ q' = Append(q, "play")                         \* a key, or the button on the headphones
        /\ UNCHANGED <<svc, toPl, lent, rt, aud, ui, cable, off>>
EngPlay == /\ Run /\ rt = "idle" /\ q # <<>> /\ Head(q) = "play" /\ q' = Tail(q) /\ playing' = TRUE
           /\ UNCHANGED <<svc, toPl, lent, rt, vol, clock, line, stale, ui, cable, off>>
EngRoute == /\ Run /\ q # <<>> /\ Head(q) = "route"                                     \* out_route
            /\ CASE rt = "idle"   -> rt' = "quiet1" /\ playing' = FALSE /\ UNCHANGED <<q, vol, clock>>
                 [] rt = "quiet1" -> rt' = "port" /\ vol' = "quiet" /\ UNCHANGED <<q, playing, clock>>
                 [] rt = "port"   -> rt' = "quiet2" /\ vol' = "max" /\ clock' = TRUE /\ UNCHANGED <<q, playing>>
                 [] rt = "quiet2" -> /\ rt' = "idle" /\ q' = Tail(q) /\ UNCHANGED <<playing, clock>>
                                     /\ vol' = IF "noquiet" \in Mut THEN vol ELSE "quiet"
            /\ UNCHANGED <<svc, toPl, lent, line, stale, ui, cable, off>>
Raise == /\ Run /\ playing /\ vol = "quiet" /\ vol' = "set"
         /\ UNCHANGED <<svc, toPl, lent, q, rt, playing, clock, line, stale, ui, cable, off>>
Pause == /\ Run /\ playing /\ playing' = FALSE /\ vol' = "quiet"
         /\ UNCHANGED <<svc, toPl, lent, q, rt, clock, line, stale, ui, cable, off>>

(* ---- the UI loop ---- *)
GoDark == /\ Run /\ ~dark /\ dark' = TRUE
          /\ UNCHANGED <<svc, toPl, lent, q, rt, aud, stir, keyq, slept, cable, off>>
Light == /\ Run /\ (keyq \/ (slept /\ "nolight" \notin Mut))                             \* after_sleep
         /\ dark' = FALSE /\ stir' = TRUE /\ keyq' = FALSE /\ slept' = FALSE
         /\ UNCHANGED <<svc, toPl, lent, q, rt, aud, cable, off>>

(* ---- somebody ---- *)
Wakes == pc' = "woke" /\ slept' = TRUE
\* late: the kernel sees the waiting interrupt and turns back (EBUSY). early: only the event is left.
Press == /\ ~off
         /\ \/ Run /\ dark' = FALSE /\ stir' = TRUE /\ UNCHANGED <<pc, keyq, slept>>
            \/ pc = "enter" /\ pc' = "resume" /\ keyq' = TRUE /\ UNCHANGED <<dark, stir, slept>>
            \/ pc = "enter" /\ Gap /\ keyq' = TRUE /\ UNCHANGED <<pc, dark, stir, slept>>
            \/ pc = "asleep" /\ Wakes /\ keyq' \in BOOLEAN /\ UNCHANGED <<dark, stir>>   \* a short press leaves no event
         /\ UNCHANGED <<self, answered, toPl, lent, q, rt, aud, cable, off>>
Plug == /\ ~off /\ ~cable /\ cable' = TRUE
        /\ \/ Run /\ UNCHANGED <<pc, slept>>
           \/ pc = "enter" /\ pc' = "resume" /\ UNCHANGED slept
           \/ pc = "enter" /\ Gap /\ UNCHANGED <<pc, slept>>
           \/ pc = "asleep" /\ Wakes
        /\ UNCHANGED <<self, answered, toPl, lent, q, rt, aud, dark, stir, keyq, off>>
Unplug == /\ cable /\ cable' = FALSE /\ UNCHANGED <<svc, toPl, lent, q, rt, aud, ui, off>>
ChooseLine == /\ Run /\ ~lent /\ ~dark /\ ~line /\ line' = TRUE /\ stale' = FALSE
              /\ playing' = FALSE /\ vol' = (IF playing THEN "quiet" ELSE vol)
              /\ UNCHANGED <<svc, toPl, lent, q, rt, clock, ui, cable, off>>
Swap == /\ ~off                       \* another plug in the headphone socket. Awake: an event, line out goes off
        /\ IF pc = "asleep" THEN stale' = line /\ UNCHANGED line ELSE line' = FALSE /\ stale' = FALSE
        /\ UNCHANGED <<svc, toPl, lent, q, rt, playing, vol, clock, ui, cable, off>>

Machine == Tick \/ Ask \/ Answer \/ GiveUp \/ Look \/ Down \/ EarlyTick \/ Done \/ Resume \/ LetGo \/ Route
           \/ EngPlay \/ EngRoute \/ Raise \/ Light
Next == Machine \/ AskNow \/ Play \/ Pause \/ GoDark \/ Press \/ Plug \/ Unplug \/ ChooseLine \/ Swap
Safety == Init /\ [][Next]_vars
Fair == /\ WF_vars(Tick) /\ WF_vars(Ask) /\ WF_vars(Answer) /\ WF_vars(Look) /\ WF_vars(Down) /\ WF_vars(Done)
        /\ WF_vars(Resume) /\ WF_vars(Route) /\ WF_vars(EngPlay) /\ WF_vars(EngRoute) /\ WF_vars(Light)
        /\ WF_vars(LetGo) /\ SF_vars(LetGo /\ pc = "ask")    \* and the player answers in time now and then
Spec == Safety /\ Fair

(* ---- what must hold ---- *)
TypeOK == /\ pc \in {"rest", "ask", "sync", "enter", "asleep", "woke", "resume"} /\ Len(toPl) <= 2
          /\ rt \in {"idle", "quiet1", "port", "quiet2"} /\ vol \in {"quiet", "set", "max"} /\ Len(q) <= 2
          /\ {self, answered, lent, playing, clock, line, stale, dark, stir, cable, keyq, slept, off} \subseteq BOOLEAN
NeverAsleepPlaying == pc = "asleep" => ~playing /\ q = <<>> /\ rt = "idle"
PlaysOnALiveDac    == playing => clock                    \* else the sound stands still
NeverLoud          == playing => vol # "max" /\ ~stale    \* full level into headphones
NoCableInSleep     == pc = "asleep" => ~cable             \* not with Gap
NotOffAfterWake    == ~off
SleepEnds   == slept ~> ~dark                             \* whatever woke it, the screen comes on
PressSeen   == keyq ~> ~dark                              \* not with Gap: one more press is needed
AudioBack   == lent ~> (~lent \/ pc = "asleep")
Sleeps      == <>[](dark /\ ~playing /\ ~cable /\ q \in {<<>>, <<"route">>}) => <>(pc = "asleep")
NeverSleeps == pc # "asleep"                              \* must be violated: shows that the model sleeps
=============================================================================
