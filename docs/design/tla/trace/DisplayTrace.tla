--------------------------- MODULE DisplayTrace ---------------------------
(* Trace validation, as in LifecycleTrace.tla. DisplayLogs (made by display_trace.c) holds runs of
   the real hiby_display.c on a fake kernel. Each entry says whose turn it was and what the state
   was after it. Steps the log cannot see, such as the parts of a frame in halo_hiby.cpp, may
   happen in between. halo_hiby.cpp, halo_system.cpp and halo_input.cpp are not run here. *)
EXTENDS Display, Sequences, TLC
L == INSTANCE DisplayLogs

VARIABLES num, at, hid
tvars == <<vars, num, at, hid>>

Same(e) ==
  /\ st = (0 :> e.st0 @@ 1 :> e.st1) /\ front = e.front /\ lastGet = e.lastGet /\ pend = e.pend /\ xfer = e.xfer
  /\ bufStale = (0 :> e.buf0 @@ 1 :> e.buf1) /\ panelStale = e.panel /\ owed = (0 :> e.owed0 @@ 1 :> e.owed1)
  /\ lit = e.lit /\ dirty = e.dirty /\ inflight = e.inflight /\ eofNew = e.eof /\ lightDue = e.due
  /\ Dark = e.dark /\ cont = e.cont

Most(w) == CASE w = "app" -> 20 [] w \in {"sleep", "wake"} -> 14 [] OTHER -> 1
Least(w) == IF w = "app" THEN 0 ELSE 1
Turn(w) ==
  CASE w = "app" -> App
    [] w = "te" -> TE
    [] w = "busy" -> TEbusy
    [] w = "eof" -> EOF
    [] w = "stop" -> Stop
    [] w = "cont" -> Cont
    [] w = "other" -> Other
    [] w = "dies" -> OtherDies
    [] w = "sleep" -> App \/ Time
    [] w = "wake" -> App \/ User

TInit == Init /\ num \in 1..Len(L!Logs) /\ at = 0 /\ hid = 0
TNext ==
  /\ at < Len(L!Logs[num]) /\ num' = num
  /\ LET e == L!Logs[num][at + 1] IN
     \/ hid < Most(e.who) /\ Turn(e.who) /\ vars # vars' /\ hid' = hid + 1 /\ at' = at
     \/ hid >= Least(e.who) /\ Same(e) /\ UNCHANGED vars /\ hid' = 0 /\ at' = at + 1
TSpec == TInit /\ [][TNext]_tvars

(* one counter for each run: how far it was explained. Needs -workers 1 *)
ASSUME \A r \in 1..Len(L!Logs) : TLCSet(r, 0)
Note == TLCGet(num) >= at \/ TLCSet(num, at)
Accepted ==
  /\ \A r \in 1..Len(L!Logs) : \/ TLCGet(r) = Len(L!Logs[r])
                               \/ PrintT(<<"NOT EXPLAINED, run", r, "entry", TLCGet(r) + 1, L!Logs[r][TLCGet(r) + 1]>>)
  /\ \A r \in 1..Len(L!Logs) : TLCGet(r) = Len(L!Logs[r])
=============================================================================
