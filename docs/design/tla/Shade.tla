------------------------------- MODULE Shade -------------------------------
(* The layer above the pages: lock, clock, charging, panel, idle page, and the dark screen.
   From docs/design/ui3/UI3-SPEC.md, sections 1.3, 2, 2.7, 3.3 to 3.5, 6.1, 6.2 and 7.2.

   Fix : decisions where the text is silent, contradicts itself or does harm. {} is the text
         as written. All lists them; the code should have all of them.
   Mut : mistakes put in on purpose, to see that TLC finds them.
   Feat: which parts take part, so that each run stays small.

   DARK of the spec is light = "off". The shade is NONE then: going dark ends every state, and
   Power decides anew what comes. Time is not counted: a timer may end at any moment after it
   was set, if no finger rests on the glass. That allows more orders than the real clock. *)
EXTENDS Naturals, FiniteSets

CONSTANTS Feat, Fix, Mut, Vary      \* Vary: settings that take part with both values, others are on

VARIABLES
  (* the shade and the screen *)
  sh,       \* "EMPTY", "LOCK", "CLOCK", "CHARGING", "PANEL", "IDLE", "NONE"
  kind,     \* of IDLE: "page" (cover, clock or wall, music on), "charge" (Clock While Charging)
  child,    \* of PANEL: "none", "sheet", "dialog"
  light,    \* "bright", "dim", "off"
  ovr,      \* halo_system_idle_override: "none" (0,0), "lock" (8 s, 10 s), "charge" (15 s, 0), "five" (15 s, 5 min)
  run,      \* the knob was let go past 75 % and runs to its end
  locked,   \* dark since, and nobody pressed Power
  grace,    \* less than 5 s since the idle timer made it dark: "use", or "lock" from LOCK or CLOCK
  (* the world *)
  set,      \* settings: lock, tow (Time On Wake), clk (clock is valid), idle, chg (Clock While
            \* Charging), never (Screen Off = Never)
  cable, music, flat, power,
  (* the page below *)
  below,    \* top page: "np" Now Playing, "page", "busy" (USB storage: no panel over it)
  dlg,      \* open on that page: "none", "dialog" (or sheet), "keyb"
  pend,     \* came by itself and waits: "none", "toast", "dialog"
  (* the hand *)
  finger,   \* who owns the touch that is down: "up", "page", "shade", "eaten"
  kp,       \* Play or Previous: "up", "armed" (down, nothing done yet), "done", "soon" (held 0.6 s,
            \* not yet 0.8 s), "twice" (one press did two things)
  mode      \* "free"; "out": somebody only wants the last page; "quiet": nobody there

scr  == <<sh, kind, child, light, ovr, run, locked, grace>>
wld  == <<set, cable, music, flat, power>>
pgs  == <<below, dlg, pend>>
usr  == <<finger, kp, mode>>
vars == <<scr, wld, pgs, usr>>

All == {"grace", "chargeout", "idlecable", "zero", "clocktouch", "hold", "storage", "btrow", "toast", "crash", "overdialog"}
Names == {"lock", "tow", "clk", "idle", "chg", "never"}
On    == power = "on"
Lit   == light # "off"
Free  == On /\ mode = "free"
Calm  == finger = "up"                      \* a resting finger counts as activity
Rank(s) == CASE s = "EMPTY" -> 6 [] s \in {"LOCK", "CLOCK"} -> 5 [] s = "CHARGING" -> 4
             [] s = "PANEL" -> 3 [] s = "IDLE" -> 2 [] OTHER -> 1
Grab  == IF finger = "up" THEN "up" ELSE IF "keeptouch" \in Mut THEN finger ELSE "eaten"

Init ==
  /\ set \in {s \in [Names -> BOOLEAN] : \A n \in Names \ Vary : s[n]}
  /\ sh = "NONE" /\ kind = "none" /\ child = "none" /\ light = "bright" /\ ovr = "none"
  /\ run = FALSE /\ locked = FALSE /\ grace = "no"
  /\ cable \in BOOLEAN /\ music \in {"play", "pause", "stop"} /\ flat = FALSE /\ power = "on"
  /\ below = "page" /\ dlg = "none" /\ pend = "none" /\ finger = "up" /\ kp = "up" /\ mode = "free"

-----------------------------------------------------------------------------
(* The one way to change the state. The timer call goes with it, as in the table of 2.6. *)
To(s, k, l) ==
  /\ sh' = s /\ kind' = k /\ light' = l /\ child' = "none" /\ run' = FALSE
  /\ ovr' = CASE s \in {"LOCK", "CLOCK"} -> "lock"
              [] k = "charge" -> "charge"
              [] k = "page" /\ set.never /\ ~cable -> "five"
              [] OTHER -> IF "forgetovr" \in Mut /\ sh = "LOCK" THEN ovr ELSE "none"
GoDark(g) ==
  /\ sh' = "NONE" /\ kind' = "none" /\ light' = "off" /\ child' = "none" /\ ovr' = "none"
  /\ run' = (run /\ "runon" \in Mut) /\ locked' = TRUE /\ grace' = g
(* the player is off: one state is enough *)
SwitchOff ==
  /\ power' = "off" /\ sh' = "NONE" /\ kind' = "none" /\ child' = "none" /\ light' = "off" /\ ovr' = "none"
  /\ run' = FALSE /\ locked' = TRUE /\ grace' = "no" /\ cable' = FALSE /\ music' = "stop" /\ flat' = FALSE
  /\ below' = "page" /\ dlg' = "none" /\ pend' = "none" /\ finger' = "up" /\ kp' = "up"
  /\ UNCHANGED <<set, mode>>

(* ---- Power ---- *)
Empty0 == flat /\ ("zero" \in Fix => ~cable)
WakeTo ==                                    \* 2.1, "Power opens"
  IF Empty0 THEN "EMPTY"
  ELSE IF grace = "use" \/ (grace = "lock" /\ "grace" \notin Fix) THEN "NONE"
  ELSE IF music # "stop" /\ set.lock THEN "LOCK"
  ELSE IF music = "stop" /\ set.tow /\ set.clk THEN "CLOCK" ELSE "NONE"
Wake == light = "off" \/ sh = "CHARGING"
PowerOut == Wake \/ (sh = "IDLE" /\ kind = "charge" /\ locked)   \* somebody who wants the last page
Power ==
  /\ On /\ sh # "EMPTY" /\ (Free \/ (mode = "out" /\ PowerOut))
  /\ IF Wake
     THEN /\ To(WakeTo, "none", "bright") /\ locked' = FALSE /\ grace' = "no"
          /\ set' = IF "saves" \in Mut /\ WakeTo = "LOCK" THEN [set EXCEPT !.never = FALSE] ELSE set
          /\ dlg' = IF "closesdialog" \in Mut /\ WakeTo = "LOCK" THEN "none" ELSE dlg
     ELSE /\ UNCHANGED <<set, dlg>>
          /\ IF "powerunlocks" \in Mut /\ sh = "LOCK" THEN To("NONE", "none", "bright") /\ UNCHANGED <<locked, grace>>
             ELSE GoDark("no")
  /\ finger' = Grab
  /\ UNCHANGED <<cable, music, flat, power, below, pend, kp, mode>>
PowerHeld == Free /\ SwitchOff               \* 1.5 s, in every state

(* ---- touch ---- *)
TouchDown ==
  /\ On /\ finger = "up" /\ (Free \/ (mode = "out" /\ Lit /\ sh \in {"LOCK", "CLOCK", "PANEL", "IDLE"}))
  /\ CASE light = "off" /\ "touchwakes" \notin Mut -> finger' = "eaten" /\ UNCHANGED scr
       [] light = "off" -> finger' = "eaten" /\ To("NONE", "none", "bright") /\ UNCHANGED <<locked, grace>>
       [] sh = "IDLE" ->                     \* 6.2: eaten, back to the page
            /\ finger' = "eaten"
            /\ IF "clocktouch" \in Fix /\ locked THEN UNCHANGED scr
               ELSE To("NONE", "none", "bright") /\ UNCHANGED <<locked, grace>>
       [] "tapopens" \in Mut /\ sh = "LOCK" -> finger' = "eaten" /\ To("NONE", "none", "bright") /\ UNCHANGED <<locked, grace>>
       [] light = "dim" -> /\ finger' = (IF "dimacts" \in Mut THEN "page" ELSE "eaten") /\ light' = "bright"
                           /\ UNCHANGED <<sh, kind, child, ovr, run, locked, grace>>
       [] OTHER -> /\ finger' = IF sh = "NONE" THEN "page" ELSE "shade"
                   /\ UNCHANGED scr
  /\ UNCHANGED <<wld, pgs, kp, mode>>
TouchUp == On /\ finger # "up" /\ finger' = "up" /\ UNCHANGED <<scr, wld, pgs, kp, mode>>

Nav ==                                       \* the page uses a touch: other page, dialog, music
  /\ Free /\ finger = "page" /\ finger' = "up"
  /\ \/ below' \in {"np", "page", "busy"} /\ UNCHANGED <<dlg, music>>
     \/ dlg' \in {"none", "dialog", "keyb"} /\ UNCHANGED <<below, music>>
     \/ music' \in {"play", "pause", "stop"} /\ UNCHANGED <<below, dlg>>
  /\ UNCHANGED <<scr, set, cable, flat, power, pend, kp, mode>>
OwnerSets ==
  /\ Free /\ finger = "page" /\ \E n \in Vary \ {"clk"} : set' = [set EXCEPT ![n] = ~@]
  /\ UNCHANGED <<scr, cable, music, flat, power, pgs, usr>>

(* 2.4: only let go past 75 % starts it; 80 ms later the last page *)
Slide ==
  /\ On /\ mode # "quiet" /\ sh = "LOCK" /\ finger = "shade" /\ ~run /\ run' = TRUE /\ finger' = "up"
  /\ UNCHANGED <<sh, kind, child, light, ovr, locked, grace, wld, pgs, kp, mode>>
RunEnd ==
  /\ On /\ run /\ UNCHANGED <<locked, grace, wld, pgs, kp, mode>> /\ finger' = Grab
  /\ To(IF "comeback" \in Mut THEN "PANEL" ELSE "NONE", "none", "bright")
Drag ==                                      \* 6.1: 120 px sideways, rest of that touch is eaten
  /\ On /\ mode # "quiet" /\ sh = "CLOCK" /\ finger = "shade" /\ "nodrag" \notin Mut
  /\ To("NONE", "none", "bright") /\ finger' = "eaten"
  /\ UNCHANGED <<locked, grace, wld, pgs, kp, mode>>

(* ---- panel ---- *)
PanelOk == sh = "NONE" /\ Lit /\ below # "busy" /\ dlg # "dialog"
Pull ==
  /\ Free /\ PanelOk /\ finger = "page" /\ finger' = "shade" /\ dlg' = "none"
  /\ To("PANEL", "none", "bright") /\ UNCHANGED <<locked, grace, wld, below, pend, kp, mode>>
AtPanel == On /\ sh = "PANEL" /\ child = "none" /\ finger = "shade"
AtChild == On /\ sh = "PANEL" /\ child # "none" /\ finger = "shade"
PanelClose ==                                \* push up, tap on the dark page; the finger may rest there
  /\ AtPanel /\ mode # "quiet" /\ To("NONE", "none", "bright") /\ finger' = "eaten"
  /\ UNCHANGED <<locked, grace, wld, pgs, kp, mode>>
PanelOpens ==                                \* Home, cover, hold a tile: panel first, then the page
  /\ AtPanel /\ Free /\ To("NONE", "none", "bright") /\ below' \in {"np", "page"} /\ finger' = "up"
  /\ UNCHANGED <<locked, grace, wld, dlg, pend, kp, mode>>
PanelLock ==                                 \* 3.2, lock tile
  /\ AtPanel /\ Free /\ finger' = "up"
  /\ IF set.lock /\ music # "stop" THEN To("LOCK", "none", "bright") /\ UNCHANGED <<locked, grace>> ELSE GoDark("no")
  /\ UNCHANGED <<wld, pgs, kp, mode>>
PanelAsks ==                                 \* output, sleep, USB: a sheet. High Gain: a question
  /\ AtPanel /\ Free /\ child' \in {"sheet", "dialog"} /\ finger' = "up"
  /\ UNCHANGED <<sh, kind, light, ovr, run, locked, grace, wld, pgs, kp, mode>>
ChildEnd ==                                  \* Cancel, Set, tap outside
  /\ AtChild /\ mode # "quiet" /\ finger' = "up"
  /\ IF "childloses" \in Mut THEN To("NONE", "none", "bright") /\ UNCHANGED <<locked, grace>>
     ELSE child' = "none" /\ UNCHANGED <<sh, kind, light, ovr, run, locked, grace>>
  /\ UNCHANGED <<wld, pgs, kp, mode>>
(* 7.2: the row "Bluetooth" of the output sheet opens a page. "btrow": ChildEnd, then PanelOpens *)
ChildOpens ==
  /\ "btrow" \notin Fix /\ AtChild /\ Free /\ child = "sheet" /\ To("NONE", "none", "bright")
  /\ below' = "page" /\ finger' = "up"
  /\ UNCHANGED <<locked, grace, wld, dlg, pend, kp, mode>>
(* USB storage was set on the panel, the service reports it: its page comes below *)
StorageOn ==
  /\ Free /\ sh = "PANEL" /\ child = "none" /\ below' = "busy"
  /\ IF "storage" \in Fix THEN To("NONE", "none", light) /\ finger' = Grab /\ UNCHANGED <<locked, grace>>
     ELSE UNCHANGED <<scr, finger>>
  /\ UNCHANGED <<wld, dlg, pend, kp, mode>>

(* ---- keys ---- *)
(* what a key does to the light: a dark screen stays dark, IDLE stays low, else bright *)
KeyLight == IF light = "off" \/ (sh = "IDLE" /\ "keylights" \notin Mut) THEN light ELSE "bright"
KeyFrame == light' = KeyLight /\ UNCHANGED <<sh, kind, child, ovr, run, locked, grace, set, cable, flat, power, pgs, finger, mode>>
Acts == \/ UNCHANGED music
        \/ music' = (IF music = "play" THEN "pause" ELSE "play")
        \/ music' = "stop"                   \* Next after the last song
KeyQuick == "keys" \in Feat /\ Free /\ sh # "EMPTY" /\ Acts /\ KeyFrame /\ UNCHANGED kp      \* Next, Volume
KeyDown ==                                   \* Play, Previous: on press in the dark, else on release
  /\ "keys" \in Feat /\ Free /\ sh # "EMPTY" /\ kp = "up" /\ KeyFrame
  /\ IF light = "off" THEN Acts /\ kp' = "done" ELSE UNCHANGED music /\ kp' = "armed"
KeyUp ==
  /\ "keys" \in Feat /\ On /\ kp \in {"armed", "done", "soon"}
  /\ CASE kp = "armed" -> Acts /\ kp' = "up"
       [] kp = "soon"  -> Acts /\ kp' = "twice"      \* 3.5: "held under 0.8 s, act on release"
       [] OTHER        -> UNCHANGED music /\ kp' = "up"
  /\ KeyFrame
KeyHold ==
  /\ "keys" \in Feat /\ Free /\ kp = "armed"
  /\ UNCHANGED <<locked, grace, wld, below, pend, mode>>
  /\ \/ /\ PanelOk /\ To("PANEL", "none", "bright") /\ dlg' = "none" /\ finger' = Grab      \* Play, 0.6 s
        /\ kp' = IF "hold" \in Fix THEN "done" ELSE "soon"
     \/ /\ sh = "PANEL" /\ child = "none" /\ To("NONE", "none", "bright") /\ finger' = Grab \* Play, Previous
        /\ kp' = IF "hold" \in Fix THEN "done" ELSE "soon"
        /\ UNCHANGED dlg
     \/ /\ sh = "PANEL" /\ child # "none" /\ child' = "none" /\ light' = "bright" /\ kp' = "done"   \* Previous
        /\ UNCHANGED <<sh, kind, ovr, run, dlg, finger>>
KeySlow ==                                   \* 0.8 s are over
  /\ On /\ kp = "soon" /\ kp' = "done" /\ UNCHANGED <<scr, wld, pgs, finger, mode>>

(* ---- timers ---- *)
ClockOk == cable /\ music # "play" /\ set.clk /\ set.chg /\ dlg = "none"      \* 6.2, Clock While Charging
IdleOk  == below = "np" /\ music = "play" /\ set.idle /\ dlg = "none"
OffSet  == CASE ovr = "none" -> ~set.never [] ovr = "charge" -> FALSE [] OTHER -> TRUE
Dim ==
  /\ On /\ Calm /\ light = "bright" /\ ~run /\ sh \in {"NONE", "LOCK", "CLOCK", "PANEL"}
  /\ IF sh = "NONE" /\ IdleOk THEN To("IDLE", "page", "dim") ELSE light' = "dim" /\ UNCHANGED <<sh, kind, child, ovr, run>>
  /\ UNCHANGED <<locked, grace, wld, pgs, usr>>
ClockStart ==
  /\ On /\ Calm /\ sh = "NONE" /\ Lit /\ ClockOk /\ To("IDLE", "charge", "dim")
  /\ UNCHANGED <<locked, grace, wld, pgs, usr>>
Off ==
  /\ On /\ Calm /\ light = "dim" /\ OffSet /\ ~run /\ ~(sh = "NONE" /\ ClockOk)
  /\ GoDark(IF sh \in {"LOCK", "CLOCK"} THEN "lock" ELSE "use")
  /\ UNCHANGED <<wld, pgs, usr>>
ChargeEnd ==                                 \* 2.7: 5 s, then dark or the clock
  /\ On /\ sh = "CHARGING" /\ UNCHANGED <<wld, pgs, kp, mode>> /\ finger' = Grab
  /\ IF set.chg /\ set.clk /\ music # "play" /\ ("overdialog" \in Fix => dlg = "none")
     THEN To("IDLE", "charge", "dim") /\ UNCHANGED <<locked, grace>> ELSE GoDark("no")
EmptyEnd == On /\ sh = "EMPTY" /\ SwitchOff
GraceEnd == On /\ grace # "no" /\ grace' = "no" /\ UNCHANGED <<sh, kind, child, light, ovr, run, locked, wld, pgs, usr>>
Again ==                                     \* a mistake: looks at the cable, not at its coming
  /\ "level" \in Mut /\ On /\ light = "off" /\ cable /\ music = "stop"
  /\ To("CHARGING", "none", "bright") /\ UNCHANGED <<locked, grace, wld, pgs, usr>>

(* ---- things that come by themselves ---- *)
CableIn ==
  /\ Free /\ ~cable /\ cable' = TRUE
  /\ IF light = "off" /\ music = "stop" THEN To("CHARGING", "none", "bright") /\ UNCHANGED <<locked, grace>>
     ELSE /\ ovr' = IF kind = "page" /\ "idlecable" \in Fix THEN "none" ELSE ovr
          /\ UNCHANGED <<sh, kind, child, light, run, locked, grace>>
  /\ UNCHANGED <<set, music, flat, power, pgs, usr>>
CableOut ==
  /\ Free /\ cable /\ cable' = FALSE
  /\ IF kind = "charge" \/ (sh = "CHARGING" /\ "chargeout" \in Fix) THEN GoDark("no") /\ finger' = Grab
     ELSE /\ ovr' = IF kind = "page" /\ set.never /\ "idlecable" \in Fix THEN "five" ELSE ovr
          /\ UNCHANGED <<sh, kind, child, light, run, locked, grace, finger>>
  /\ UNCHANGED <<set, music, flat, power, pgs, kp, mode>>
(* Also the buttons on the lock page (2.4): they change the music and nothing else here. Whether they are shown is
   not in the model: it never changes sh, light or run. *)
MusicChange ==                               \* the list ends, AirPlay starts, a remote control
  /\ Free /\ music' \in {"play", "pause", "stop"} /\ UNCHANGED <<scr, set, cable, flat, power, pgs, usr>>
Flat ==                                      \* the gauge says 0 %; with a cable it may rise again
  /\ "flat" \in Feat /\ Free /\ flat' = ~flat /\ (flat => cable) /\ (~flat => ~cable)
  /\ UNCHANGED <<scr, set, cable, music, power, pgs, usr>>
EmptyComes ==                                \* HUI_EV_POWER_OFF, value 1
  /\ "flat" \in Feat /\ Free /\ flat /\ ~cable /\ sh # "EMPTY" /\ To("EMPTY", "none", "bright") /\ finger' = Grab
  /\ UNCHANGED <<locked, grace, wld, pgs, kp, mode>>
Arrive ==
  /\ "things" \in Feat /\ Free /\ pend = "none" /\ pend' \in {"toast", "dialog"}
  /\ UNCHANGED <<scr, wld, below, dlg, usr>>
Show ==                                      \* 1.3: not over LOCK, CLOCK, CHARGING, IDLE
  /\ On /\ pend # "none" /\ pend' = "none" /\ UNCHANGED <<wld, below, usr>>
  /\ \/ /\ sh = "NONE" /\ dlg = "none" /\ (Lit \/ "toast" \notin Fix)
        /\ dlg' = IF pend = "dialog" THEN "dialog" ELSE dlg
        /\ UNCHANGED scr
     \/ /\ sh = "PANEL" /\ child = "none" /\ Calm /\ UNCHANGED dlg             \* a toast: the name line
        /\ child' = IF pend = "dialog" THEN "dialog" ELSE "none"
        /\ UNCHANGED <<sh, kind, light, ovr, run, locked, grace>>
     \/ "showover" \in Mut /\ sh = "LOCK" /\ UNCHANGED <<scr, dlg>>
(* The process dies, the wrapper starts it again. halo_system.cpp starts lit. *)
Crash ==
  /\ "crash" \in Feat /\ Free /\ sh # "EMPTY" /\ UNCHANGED <<set, cable, flat, power, mode>>
  /\ sh' = "NONE" /\ kind' = "none" /\ child' = "none" /\ ovr' = "none" /\ run' = FALSE /\ grace' = "no"
  /\ below' = "page" /\ dlg' = "none" /\ pend' = "none" /\ finger' = Grab /\ kp' = "up"
  /\ music' = IF music = "stop" THEN "stop" ELSE "pause"
  /\ IF "crash" \in Fix /\ (locked \/ sh \in {"LOCK", "CLOCK"}) THEN light' = "off" /\ locked' = TRUE
     ELSE light' = "bright" /\ UNCHANGED locked

-----------------------------------------------------------------------------
(* ---- what must be true in every state ---- *)
TypeOK ==
  /\ sh \in {"EMPTY", "LOCK", "CLOCK", "CHARGING", "PANEL", "IDLE", "NONE"}
  /\ kind \in {"none", "page", "charge"} /\ (kind # "none" <=> sh = "IDLE")
  /\ child \in {"none", "sheet", "dialog"} /\ (child # "none" => sh = "PANEL")
  /\ light \in {"bright", "dim", "off"} /\ (light = "off" => sh = "NONE" /\ locked) /\ (sh = "IDLE" => light = "dim")
  /\ ovr \in {"none", "lock", "charge", "five"} /\ (run => sh = "LOCK")
  /\ grace \in {"no", "use", "lock"} /\ finger \in {"up", "page", "shade", "eaten"}
(* The page owns a touch only when it is really seen *)
PageDeaf == finger = "page" => sh = "NONE" /\ light = "bright"
OvrReset == sh = "NONE" => ovr = "none"
OvrFits  == ovr = CASE sh \in {"LOCK", "CLOCK"} -> "lock" [] kind = "charge" -> "charge"
                    [] kind = "page" /\ set.never /\ ~cable -> "five" [] OTHER -> "none"
(* Out of the dark to anything that obeys a finger: only after Power *)
OnlyPowerOpens == Lit /\ locked => sh \in {"CHARGING", "EMPTY"} \/ kind = "charge"
ClockNeedsCable == kind = "charge" => cable
PageNeedsCable  == sh = "CHARGING" => cable
PanelPlace == sh \in {"PANEL", "IDLE"} => dlg = "none" /\ (sh = "PANEL" => below # "busy")
OnePressOneAct == kp # "twice"

(* ---- the whole ---- *)
Over  == power = "off" /\ UNCHANGED vars
Rest  == On /\ mode # "free" /\ UNCHANGED vars     \* "out" and "quiet" may stand still
Timer == Dim \/ ClockStart \/ Off \/ ChargeEnd \/ EmptyEnd \/ GraceEnd \/ RunEnd \/ Again \/ KeySlow
User  == Power \/ PowerHeld \/ TouchDown \/ TouchUp \/ Nav \/ OwnerSets \/ Slide \/ Drag \/ Pull \/ PanelClose
         \/ PanelOpens \/ PanelLock \/ PanelAsks \/ ChildEnd \/ ChildOpens \/ KeyQuick \/ KeyDown \/ KeyUp \/ KeyHold
World == CableIn \/ CableOut \/ MusicChange \/ Flat \/ EmptyComes \/ Arrive \/ Show \/ StorageOn \/ Crash
Next  == User \/ Timer \/ World \/ Over \/ Rest
Safety == Init /\ [][Next]_vars
(* For the two questions about the end: start not at the beginning but in every state that the
   invariants allow, and nothing comes from outside any more. These are more states than can be
   reached, apart from four things left out: a key that is down, a waiting toast, an open keyboard,
   the USB page. None of them stops a timer or a way out. *)
AnyInit ==
  /\ set \in {s \in [Names -> BOOLEAN] : \A n \in Names \ Vary : s[n]}
  /\ power = "on" /\ kp = "up" /\ mode \in Feat \cap {"out", "quiet"}
  /\ cable \in BOOLEAN /\ music \in {"play", "pause", "stop"} /\ flat \in {FALSE, "flat" \in Feat}
  /\ light \in {"bright", "dim", "off"}
  /\ sh \in {"EMPTY", "LOCK", "CLOCK", "CHARGING", "PANEL", "IDLE", "NONE"}
  /\ kind \in {"none", "page", "charge"} /\ child \in {"none", "sheet", "dialog"}
  /\ ovr \in {"none", "lock", "charge", "five"} /\ OvrFits
  /\ run \in BOOLEAN /\ locked \in BOOLEAN /\ grace \in {"no", "use", "lock"}
  /\ finger \in {"up", "page", "shade", "eaten"} /\ TypeOK /\ PageDeaf /\ ClockNeedsCable /\ PageNeedsCable
  /\ OnlyPowerOpens
  /\ pend \in {"none", "dialog"}
  /\ IF "quiet" \in Feat THEN below \in {"np", "page"} /\ dlg \in {"none", "dialog"}
     ELSE below = "page" /\ dlg = "none"       \* who wants out does not wait for the idle page
  /\ PanelPlace
(* Strong fairness: a lock page may go dark under the hand now and then, but not every time *)
Spec == /\ AnyInit /\ [][Next]_vars
        /\ WF_vars(Dim) /\ WF_vars(Off) /\ WF_vars(ClockStart) /\ WF_vars(ChargeEnd) /\ WF_vars(EmptyEnd)
        /\ WF_vars(GraceEnd) /\ WF_vars(RunEnd) /\ WF_vars(Again) /\ WF_vars(TouchUp) /\ WF_vars(KeyUp) /\ WF_vars(Show)
        /\ SF_vars(mode = "out" /\ Power) /\ SF_vars(mode = "out" /\ light = "bright" /\ TouchDown)
        /\ SF_vars(mode = "out" /\ light = "dim" /\ TouchDown)
        /\ SF_vars(mode = "out" /\ Slide) /\ SF_vars(mode = "out" /\ Drag)
        /\ SF_vars(mode = "out" /\ PanelClose) /\ SF_vars(mode = "out" /\ ChildEnd)

(* ---- what each step must obey ---- *)
Dies == Crash \/ power' = "off"
PowerRule ==                                 \* the tables of 2.1, 2.7 and 6.2, written down again
  [][Power =>
      IF light # "off" /\ sh # "CHARGING" THEN light' = "off" /\ sh' = "NONE" /\ child' = "none"
      ELSE /\ light' = "bright"
           /\ sh' = "EMPTY" \/ grace = "use" \/ sh' = (CASE music # "stop" -> IF set.lock THEN "LOCK" ELSE "NONE"
                                     [] set.tow /\ set.clk -> "CLOCK" [] OTHER -> "NONE")
           /\ grace = "use" => sh' \in {"NONE", "EMPTY"}]_vars
DarkStays ==
  [][light = "off" /\ light' # "off" => Power \/ sh' = "EMPTY" \/ (sh' = "CHARGING" /\ ~cable /\ cable')]_vars
EmptyNeedsBattery == [][sh' = "EMPTY" /\ sh # "EMPTY" => ~cable]_vars
(* A weaker state never follows a stronger one, and never comes without its reason *)
NoComeBack ==
  [][/\ Rank(sh') < Rank(sh) => sh' = "NONE" \/ (sh = "CHARGING" /\ kind' = "charge")
     /\ sh' # sh => CASE sh' = "PANEL" -> sh = "NONE" /\ light # "off"
                      [] sh' = "IDLE"  -> sh = "CHARGING" \/ (sh = "NONE" /\ light # "off" /\ finger = "up")
                      [] sh' = "LOCK"  -> light = "off" \/ sh \in {"CHARGING", "PANEL"}
                      [] sh' = "CLOCK" -> light = "off" \/ sh = "CHARGING"
                      [] OTHER -> TRUE]_vars
(* LOCK opens by the knob, CLOCK by the drag, nothing else. The screen may always go dark. *)
WayOutOnly == [][light' # "off" /\ sh' = "NONE" => (sh = "LOCK" => run) /\ (sh = "CLOCK" => finger' = "eaten")]_vars
ChildEnds  == [][child # "none" /\ child' = "none" => sh' \in {"PANEL", "EMPTY"} \/ light' = "off" \/ Dies]_vars
DialogKept == [][dlg # "none" /\ dlg' # dlg => (sh = "NONE" /\ light # "off") \/ Dies]_vars
SettingsKept == [][set' # set => OwnerSets]_vars
ThingsWait == [][pend # "none" /\ pend' = "none" =>
                 (sh \in {"NONE", "PANEL"} /\ (pend = "toast" => light # "off")) \/ Dies]_vars
KeyRule    == [][KeyQuick \/ KeyDown => sh' = sh /\ light' = (IF light = "off" \/ sh = "IDLE" THEN light ELSE "bright")]_vars
DimTouch   == [][TouchDown /\ light # "bright" => finger' = "eaten"]_vars

(* ---- what must happen in the end ---- *)
WayToLastPage == (mode = "out") ~> ((sh = "NONE" /\ Lit) \/ power = "off")
(* Nobody there: it comes to rest in the dark, or where the owner or the cable keeps it lit. "<>[]"
   and not "<>": a screen that goes dark and lights up again and again is not at rest. *)
AtRest == \/ light = "off"
          \/ set.never /\ sh \in {"NONE", "PANEL"}
          \/ cable /\ sh = "IDLE" /\ (kind = "charge" \/ set.never)
ComesToRest == <>[]AtRest
=============================================================================
