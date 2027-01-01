---------------------------- MODULE OutputReach ----------------------------
(* Are the rules of Output.tla about something? Every program step and every "if"
   part of a rule must be seen at least once. TLC ends when all were seen, or
   prints the ones that are missing. One worker only (TLCSet is per worker).     *)
EXTENDS Output

CONSTANT Skip       \* names this configuration cannot reach

CtlPc == {"b1", "b3", "hEnd", "r0", "r1", "r2", "r4", "r6", "r7", "r8", "v1", "v2", "v3", "v4", "b0"}
AudPc == {"start2", "aRet", "yield", "aWait", "xLock", "feed", "put", "full", "arm0", "arm1", "conf",
          "tstart", "set0", "set1", "tick", "tput", "ramp1", "ramp2", "svc", "svc2", "svc3", "svc4", "f3"}
AnyPc == {"wL", "wR", "xDrop", "xQ", "xQ2", "xE", "slp"}

Seen(n) == CASE n = "music heard"                    -> Audible
  [] n = "loud value not ours, stream silent"        -> D.pcm = "run" /\ \E c \in Ch : ~D.own[c] /\ D.reg[c] < Q
  [] n = "mute job pending, stream started again"    -> D.pcm = "run" /\ D.run # Off /\ D.rv = Q
  [] n = "stream started on full quiet"              -> D.pcm = "run" /\ D.q["L"] /\ D.q["R"]
  [] n = "StopsClosed: closed, kernel stream open"   -> O.io = No /\ O.st = "CLOSED" /\ D.pcm = "setup"
  [] n = "StopsClosed: fault"                        -> O.io = No /\ O.st = "FAULT"
  [] n = "HaltQuiet: stop waits, audio thread in io" -> \E t \in Ctl : T[t].pc = "b3" /\ ~T[t].er /\ O.io = Aud
                                                           /\ \A c \in Ch : D.own[c]
  [] n = "one chunk more after the 255 of a stop"    -> A.pc \in {"put", "tput"} /\ \E t \in Ctl : T[t].pc = "b3"
  [] n = "RateOK: a step up was made"                -> C.credit = 0
  [] n = "SwitchCovered: port reset, mix free"       -> O.mix = No /\ D.rst # {}
  [] n = "SwitchCovered: port reset, 255 not yet"    -> D.rst = Ch
  [] n = "NotLouder: live"                           -> O.mix = No /\ O.live /\ sig = "none"
  [] n = "NotLouder: live and raised"                -> O.mix = No /\ O.live /\ O.cur > O.tgt
  [] n = "NotLouder: live and exact"                 -> O.mix = No /\ O.live /\ O.cur = O.tgt
  [] n = "VolErrFault: a volume write failed"        -> A.pc = "aRet" /\ A.why = "mix"
  [] n = "NoLockCycle: one waits for io"             -> \E t \in Thr : WantIo(t) /\ O.io \notin {No, t}
  [] n = "NoLockCycle: one waits for mix"            -> \E t \in Thr : WantMix(t) /\ O.mix \notin {No, t}
  [] n = "crash handler wrote 255"                   -> sig = "s3"
  [] n = "underrun"                                  -> D.pcm = "xrun"
  [] OTHER -> n \in {T[t].pc : t \in Thr}
Names == {"music heard", "loud value not ours, stream silent", "mute job pending, stream started again",
  "stream started on full quiet", "StopsClosed: closed, kernel stream open", "StopsClosed: fault",
  "HaltQuiet: stop waits, audio thread in io", "one chunk more after the 255 of a stop",
  "RateOK: a step up was made", "SwitchCovered: port reset, mix free", "SwitchCovered: port reset, 255 not yet",
  "NotLouder: live", "NotLouder: live and raised", "NotLouder: live and exact", "VolErrFault: a volume write failed",
  "NoLockCycle: one waits for io", "NoLockCycle: one waits for mix", "crash handler wrote 255", "underrun"}
  \cup CtlPc \cup AudPc \cup AnyPc

ASSUME TLCSet(1, Names \ Skip)
Note ==
  LET left == {n \in TLCGet(1) : ~Seen(n)}
  IN IF left = TLCGet(1) THEN TRUE
     ELSE /\ TLCSet(1, left)
          /\ IF left # {} THEN TRUE
             ELSE /\ PrintT(<<"all seen", Cardinality(Names \ Skip)>>)
                  /\ TLCSet("exit", TRUE)
AllSeen == IF TLCGet(1) = {} THEN TRUE ELSE PrintT(<<"never seen", TLCGet(1)>>) /\ FALSE
=============================================================================
