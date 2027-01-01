---------------------------- MODULE EngineReach ----------------------------
(* Are the rules of Engine.tla about something? Every program step of the three
   threads, every command and every "if" part of a rule must be seen in at least
   one scenario. Prints what a scenario did not reach; the sets of all scenarios
   together must have nothing in common. One worker only (TLCSet is per worker). *)
EXTENDS Engine

Aa == {"finish", "starve2", "write", "sleep", "top", "exit", "req", "start", "started", "wrote", "wrfail", "wake",
       "ahead", "twait", "starve3", "starve4"}
Dd == {"fill", "space2", "check", "space1", "attach2", "disp", "cutwait", "open", "adv", "pick", "attach", "atsleep",
       "commit", "read", "spwait", "push", "sleep", "top", "exit"}
Cc == {"wait", "notes", "stop1", "lost", "heard", "flags", "cmds", "failed", "go1", "do", "paused", "job1", "stop_close",
       "newq_close", "stopped", "newq", "released", "release1", "route", "quit", "go2", "go3", "start2", "stop2", "stop3", "stop4",
       "job2", "tail", "top", "exit"}
Cmds == {"PLAY", "PAUSE", "STOP", "NEXT", "SEEK", "NEWQ", "CURGONE", "ROUTE", "RELEASE", "QUIT"}
Rules == {"asleep", "SettledShown: ended", "SettledShown: paused", "NotAhead: judged", "NotAhead: exact",
  "MuteIsMute: mute after music", "RightTrack: a track is due", "PlaceKept: a place is kept", "Indices: all slots used", "Indices: ring full",
  "Gapless: second track heard", "a fault", "newq and a jump"}
Seen(n) == CASE n = "asleep"            -> Asleep
  [] n = "SettledShown: ended"          -> Asleep /\ ~g.lossy /\ ~g.edited /\ g.last[1] # 0 /\ c.ended
  [] n = "SettledShown: paused"         -> Asleep /\ ~g.lossy /\ ~g.edited /\ g.last[1] # 0 /\ m.st = "PAUSED"
  [] n = "NotAhead: judged"             -> a.gen = m.jobSeq /\ m.jobDone = m.jobSeq /\ ~g.lossy /\ a.heard > 0
  [] n = "NotAhead: exact"              -> a.gen = m.jobSeq /\ m.jobDone = m.jobSeq /\ ~g.lossy /\ a.heard > 0 /\ a.heard = g.hpos
  [] n = "MuteIsMute: mute after music" -> g.mute /\ g.last[1] # 0
  [] n = "RightTrack: a track is due"   -> g.dueOn
  [] n = "PlaceKept: a place is kept"   -> Asleep /\ m.st = "PAUSED" /\ g.place[1] # 0
  [] n = "Indices: all slots used"      -> m.npush - (IF m.nctl > 0 THEN m.nctl - 1 ELSE 0) = SEGS
  [] n = "Indices: ring full"           -> m.head - m.tail = R
  [] n = "Gapless: second track heard"  -> g.last[1] = 2
  [] n = "a fault"                      -> o.st = "FAULT"
  [] n = "newq and a jump"              -> m.newq > 0 /\ c.go
SeenPc(n) == CASE n[1] = "a" -> a.pc = n[2]
  [] n[1] = "d"                         -> d.pc = n[2]
  [] n[1] = "c"                         -> c.pc = n[2]
  [] n[1] = "cmd"                       -> c.pc = "do" /\ c.cmd.t = n[2]
Names == ({"a"} \X Aa) \cup ({"d"} \X Dd) \cup ({"c"} \X Cc) \cup ({"cmd"} \X Cmds)

ASSUME TLCSet(1, Names) /\ TLCSet(2, Rules)
Note == LET p == {n \in TLCGet(1) : ~SeenPc(n)}
            q == {n \in TLCGet(2) : ~Seen(n)}
        IN /\ (IF p = TLCGet(1) THEN TRUE ELSE TLCSet(1, p))
           /\ (IF q = TLCGet(2) THEN TRUE ELSE TLCSet(2, q))
Report == PrintT(<<"not seen", TLCGet(1), TLCGet(2)>>)
=============================================================================
