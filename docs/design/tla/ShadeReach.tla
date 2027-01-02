----------------------------- MODULE ShadeReach -----------------------------
(* Are the rules of Shade.tla about something? Every state, every action and every "if" part of a
   rule must be seen at least once. TLC ends when all were seen, or prints the ones that are missing.
   One worker only (TLCSet is per worker).                                                        *)
EXTENDS Shade, TLC

(* ---- seen in a state ---- *)
Places == ({"LOCK", "CLOCK", "PANEL", "NONE"} \X {"bright", "dim"})
          \cup {<<"EMPTY", "bright">>, <<"CHARGING", "bright">>, <<"IDLE", "dim">>, <<"NONE", "off">>}
StateNames == {"panel with a sheet", "panel with a dialog", "panel with a child, dimmed", "idle page", "idle page, Never, battery",
  "idle page, Never, cable", "clock on the cable, after Power", "clock on the cable, nobody pressed Power",
  "lock over a dialog", "lock over the keyboard", "clock over a dialog", "charging over a dialog", "thing waits behind lock",
  "thing waits behind the idle page", "thing waits behind a child of the panel", "toast waits in the dark", "touch rests in the dark",
  "page owns a touch", "knob runs", "0 %, cable in, dark", "key held on lock", "music on the charging page", "idle page, music over",
  "dark 5 s ago from lock", "dark 5 s ago from use", "lock, music over", "lit for ever by Never", "USB page below lock"}
Seen(n) == CASE n = "panel with a sheet"         -> child = "sheet"
  [] n = "panel with a dialog"                   -> child = "dialog"
  [] n = "panel with a child, dimmed"            -> child # "none" /\ light = "dim"
  [] n = "idle page"                             -> kind = "page"
  [] n = "idle page, Never, battery"             -> kind = "page" /\ ovr = "five"
  [] n = "idle page, Never, cable"               -> kind = "page" /\ set.never /\ ovr = "none"
  [] n = "clock on the cable, after Power"       -> kind = "charge" /\ ~locked
  [] n = "clock on the cable, nobody pressed Power" -> kind = "charge" /\ locked
  [] n = "lock over a dialog"                    -> sh = "LOCK" /\ dlg = "dialog"
  [] n = "lock over the keyboard"                -> sh = "LOCK" /\ dlg = "keyb"
  [] n = "clock over a dialog"                   -> sh = "CLOCK" /\ dlg = "dialog"
  [] n = "charging over a dialog"                -> sh = "CHARGING" /\ dlg = "dialog"
  [] n = "thing waits behind lock"               -> sh = "LOCK" /\ pend # "none"
  [] n = "thing waits behind the idle page"      -> sh = "IDLE" /\ pend # "none"
  [] n = "thing waits behind a child of the panel" -> child # "none" /\ pend # "none"
  [] n = "toast waits in the dark"               -> light = "off" /\ pend = "toast"
  [] n = "touch rests in the dark"               -> light = "off" /\ finger = "eaten"
  [] n = "page owns a touch"                     -> finger = "page"
  [] n = "knob runs"                             -> run
  [] n = "0 %, cable in, dark"                   -> On /\ flat /\ cable /\ light = "off"
  [] n = "key held on lock"                      -> sh = "LOCK" /\ kp = "armed"
  [] n = "music on the charging page"            -> sh = "CHARGING" /\ music = "play"
  [] n = "idle page, music over"                 -> kind = "page" /\ music = "stop"
  [] n = "dark 5 s ago from lock"                -> grace = "lock"
  [] n = "dark 5 s ago from use"                 -> grace = "use"
  [] n = "lock, music over"                      -> sh = "LOCK" /\ music = "stop"
  [] n = "lit for ever by Never"                 -> sh = "NONE" /\ light = "dim" /\ set.never /\ ~ClockOk
  [] n = "USB page below lock"                   -> sh = "LOCK" /\ below = "busy"

(* ---- seen in a step: who did it, from where to where ---- *)
Now(s)  == IF light = "off" THEN "DARK" ELSE IF s = "IDLE" THEN kind ELSE s
Then(s) == IF light' = "off" THEN "DARK" ELSE IF s = "IDLE" THEN kind' ELSE s
ActNames == {"PowerHeld", "Nav", "OwnerSets", "Slide", "RunEnd", "Drag", "Pull", "PanelClose", "PanelOpens", "PanelAsks", "ChildEnd",
  "StorageOn", "KeyQuick", "KeyDown", "KeyUp", "KeyHold", "Dim", "ClockStart", "Off", "ChargeEnd", "EmptyEnd", "GraceEnd",
  "CableIn", "CableOut", "MusicChange", "Flat", "EmptyComes", "Arrive", "Show", "Crash"}
Did(n) == CASE n = "PowerHeld" -> PowerHeld [] n = "Nav" -> Nav [] n = "OwnerSets" -> OwnerSets [] n = "Slide" -> Slide
  [] n = "RunEnd" -> RunEnd [] n = "Drag" -> Drag [] n = "Pull" -> Pull [] n = "PanelClose" -> PanelClose
  [] n = "PanelOpens" -> PanelOpens [] n = "PanelAsks" -> PanelAsks [] n = "ChildEnd" -> ChildEnd [] n = "StorageOn" -> StorageOn
  [] n = "KeyQuick" -> KeyQuick [] n = "KeyDown" -> KeyDown [] n = "KeyUp" -> KeyUp [] n = "KeyHold" -> KeyHold
  [] n = "Dim" -> Dim [] n = "ClockStart" -> ClockStart [] n = "Off" -> Off [] n = "ChargeEnd" -> ChargeEnd
  [] n = "EmptyEnd" -> EmptyEnd [] n = "GraceEnd" -> GraceEnd [] n = "CableIn" -> CableIn [] n = "CableOut" -> CableOut
  [] n = "MusicChange" -> MusicChange [] n = "Flat" -> Flat [] n = "EmptyComes" -> EmptyComes [] n = "Arrive" -> Arrive
  [] n = "Show" -> Show [] n = "Crash" -> Crash
(* Every row of the tables of 2.1, 2.7 and 6.2 *)
MoveNames == ({"Power"} \X {"DARK", "CHARGING"} \X {"LOCK", "CLOCK", "NONE"})
  \cup ({"Power"} \X {"LOCK", "CLOCK", "PANEL", "page", "charge", "NONE"} \X {"DARK"}) \cup {<<"Power", "DARK", "EMPTY">>}
  \cup {<<"PanelLock", "PANEL", "LOCK">>, <<"PanelLock", "PANEL", "DARK">>}
  \cup ({"Off"} \X {"LOCK", "CLOCK", "PANEL", "page", "NONE"} \X {"DARK"})
  \cup {<<"ChargeEnd", "CHARGING", "DARK">>, <<"ChargeEnd", "CHARGING", "charge">>, <<"CableIn", "DARK", "CHARGING">>}
  \cup ({"CableOut"} \X {"CHARGING", "charge"} \X {"DARK"})
  \cup ({"EmptyComes"} \X {"DARK", "LOCK", "CLOCK", "PANEL", "page", "NONE"} \X {"EMPTY"})
  \cup ({"TouchDown"} \X {"page", "charge"} \X {"NONE"}) \cup {<<"TouchDown", "charge", "charge">>, <<"TouchDown", "DARK", "DARK">>}
  \cup {<<"Crash", "DARK", "DARK">>, <<"Crash", "LOCK", "DARK">>, <<"KeyHold", "NONE", "PANEL">>, <<"KeyHold", "PANEL", "NONE">>}
Move(n) == /\ n[2] = Now(sh) /\ n[3] = Then(sh')
           /\ CASE n[1] = "Power" -> Power [] n[1] = "PanelLock" -> PanelLock [] n[1] = "TouchDown" -> TouchDown [] OTHER -> Did(n[1])
RuleNames == {"DimTouch: lock", "ThingsWait: toast on the panel", "ThingsWait: dialog becomes a child", "DialogKept: dialog closed by the owner",
  "KeyRule: dimmed lock lights up", "KeyRule: idle page stays low", "KeyRule: acts in the dark", "ChildEnds: back to the panel",
  "ChildEnds: dark", "PowerRule: grace beats lock", "Pull closes the keyboard"}
Held(n) == CASE n = "DimTouch: lock"               -> TouchDown /\ sh = "LOCK" /\ light = "dim"
  [] n = "ThingsWait: toast on the panel"          -> Show /\ sh = "PANEL" /\ pend = "toast"
  [] n = "ThingsWait: dialog becomes a child"      -> Show /\ child' = "dialog"
  [] n = "DialogKept: dialog closed by the owner"  -> Nav /\ dlg = "dialog" /\ dlg' = "none"
  [] n = "KeyRule: dimmed lock lights up"          -> KeyQuick /\ sh = "LOCK" /\ light = "dim"
  [] n = "KeyRule: idle page stays low"            -> KeyDown /\ kind = "page"
  [] n = "KeyRule: acts in the dark"               -> KeyDown /\ light = "off" /\ music' # music
  [] n = "ChildEnds: back to the panel"            -> ChildEnd
  [] n = "ChildEnds: dark"                         -> child # "none" /\ light' = "off" /\ On
  [] n = "PowerRule: grace beats lock"             -> Power /\ grace = "use" /\ music = "play" /\ set.lock
  [] n = "Pull closes the keyboard"                -> Pull /\ dlg = "keyb"

ASSUME TLCSet(1, Places) /\ TLCSet(2, StateNames) /\ TLCSet(3, ActNames) /\ TLCSet(4, MoveNames) /\ TLCSet(5, RuleNames)
Left == <<TLCGet(1), TLCGet(2), TLCGet(3), TLCGet(4), TLCGet(5)>>
Keep(i, left) == IF left = TLCGet(i) THEN TRUE ELSE TLCSet(i, left)
Note == Keep(1, TLCGet(1) \ {<<sh, light>>}) /\ Keep(2, {n \in TLCGet(2) : ~Seen(n)})
NoteStep ==                                  \* ACTION_CONSTRAINT: looks at every step, forbids none
  /\ Keep(3, {n \in TLCGet(3) : ~Did(n)}) /\ Keep(4, {n \in TLCGet(4) : ~Move(n)}) /\ Keep(5, {n \in TLCGet(5) : ~Held(n)})
  /\ IF \A i \in 1..5 : TLCGet(i) = {}
     THEN PrintT(<<"all seen", Cardinality(Places) + Cardinality(StateNames) + Cardinality(ActNames) + Cardinality(MoveNames) + Cardinality(RuleNames)>>)
          /\ TLCSet("exit", TRUE)
     ELSE TRUE
AllSeen == IF \A i \in 1..5 : TLCGet(i) = {} THEN TRUE ELSE PrintT(<<"never seen", Left>>) /\ FALSE
=============================================================================
