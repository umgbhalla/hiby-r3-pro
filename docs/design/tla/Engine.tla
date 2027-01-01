------------------------------- MODULE Engine -------------------------------
(* The play engine: app/core/engine/engine.c with its queue (eng_queue.c) and  *)
(* its sleep/wake calls (eng_os.c). Four processes: control, decode, audio,    *)
(* and the callers of the public functions (UI). A fifth, Sink, is the sound   *)
(* device that plays frames.                                                   *)
(*                                                                             *)
(* One action is one lock section, one atomic access that others can see, or   *)
(* one blocking call. Accesses that commute with everything around them are    *)
(* folded into the next action; the comment says so. The C function is named   *)
(* beside each action. Engine.md has the results and the limits.               *)
(*                                                                             *)
(* Fixes: with {} the model follows engine.c of 2 Jan 2027 00:07. Each element *)
(* repairs one bug that TLC or reading found. {"all"} is close to engine.c of  *)
(* 02:07, which has these repairs, see Engine.md.                              *)
(* Mutant: one plausible coding mistake, to show that the checks can fail.     *)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS Scenario,   \* which tracks, commands and sizes, see SC
          Fixes,      \* subset of AllFixes
          Mutant,     \* "none" or one of the names used below
          N,          \* how many commands the callers may give
          Rt          \* TRUE: one core, and the audio thread is SCHED_FIFO as on the player: while it can run, no
                      \* other thread does. FALSE: every interleaving, also if the kernel refuses SCHED_FIFO

AllFixes == {"empty", "prewake", "route", "newq", "deccur", "sdpost", "scpost", "starve", "rewind", "catchup", "gorefs", "heardgone",
             "newqheard", "tiny"}
Fix(f) == f \in Fixes \/ "all" \in Fixes
Mut(x) == Mutant = x

VARIABLES m,   \* shared memory: atomics, what lk protects, the three eng_sig
          o,   \* output object and device: state, queued frames, failures still to come
          a, d, c, ui,   \* local state of audio, decode, control, callers
          g    \* ghost: what the listener heard, and broken rules
vars == <<m, o, a, d, c, ui, g>>

(* ------------------------------ scenarios ---------------------------------- *)
(* tr: tracks (len in frames, rate class 1 or 2, bad: ok | open | read | lost). *)
(* read: after len frames the decoder returns an error. lost: the card is gone. *)
(* q: first queue, start index s. q2, s2: what eng_set_queue brings.            *)
(* R ring, B output buffer, KP the keep value, PRE start level, by rate class.  *)
Tr(l, r, b) == [len |-> l, rate |-> r, bad |-> b]
SC ==
  LET base == [tr |-> <<Tr(2,1,"ok"), Tr(1,1,"ok"), Tr(1,1,"ok")>>, q |-> <<1,2>>, s |-> 0,
               q2 |-> <<3>>, s2 |-> 0, cmds |-> {}, seek |-> {1}, faults |-> 0, xruns |-> 0,
               R |-> 3, SEGS |-> 2, B |-> <<1,1>>, KP |-> <<1,1>>, PRE |-> <<1,2>>, EXTRA |-> 1, CH |-> 1, split |-> FALSE]
  IN CASE Scenario = "gapless"   -> base
       [] Scenario = "transport" -> [base EXCEPT !.cmds = {"PAUSE","PLAY","NEXT","SEEK"}]
       [] Scenario = "stop"      -> [base EXCEPT !.cmds = {"STOP","PLAY","SEEK"}, !.seek = {1}]
       [] Scenario = "seekend"   -> [base EXCEPT !.cmds = {"SEEK"}, !.seek = {2}]
       [] Scenario = "edit"      -> [base EXCEPT !.cmds = {"INSERT","REMOVE","SEEK","PAUSE"}, !.q = <<1,2>>]
       [] Scenario = "edit3"     -> [base EXCEPT !.cmds = {"INSERT","REMOVE","NEXT"}]
       [] Scenario = "remove"    -> [base EXCEPT !.cmds = {"REMOVE","NEXT","PAUSE"}, !.q = <<1,2,3>>]
       [] Scenario = "newq"      -> [base EXCEPT !.cmds = {"SETQ","NEXT","PLAY"}, !.q = <<1,2>>, !.q2 = <<1,2,3>>, !.s2 = 2,
                                                 !.tr = <<Tr(2,1,"ok"), Tr(1,1,"ok"), Tr(2,1,"ok")>>]
       [] Scenario = "bad"       -> [base EXCEPT !.tr = <<Tr(0,1,"read"), Tr(2,1,"ok"), Tr(1,1,"open"), Tr(1,1,"read"), Tr(2,1,"ok")>>,
                                                 !.q = <<1,2,3,4,5>>, !.cmds = {"NEXT","PAUSE"}]
       [] Scenario = "allbad"    -> [base EXCEPT !.tr = <<Tr(1,1,"open"), Tr(0,1,"read"), Tr(0,1,"ok"), Tr(1,1,"open"), Tr(1,1,"ok")>>,
                                                 !.q = <<1,2,3,4,5>>, !.cmds = {"PLAY","PAUSE"}]
       [] Scenario = "lost"      -> [base EXCEPT !.tr = <<Tr(2,1,"ok"), Tr(2,1,"lost")>>, !.cmds = {"NEXT","PAUSE","PLAY"}]
       [] Scenario = "route"     -> [base EXCEPT !.cmds = {"RELEASE","ROUTE","PLAY"}, !.q = <<1>>]
       [] Scenario = "rates"     -> [base EXCEPT !.tr = <<Tr(3,2,"ok"), Tr(4,1,"ok")>>, !.PRE = <<1,3>>, !.KP = <<1,1>>, !.B = <<1,1>>,
                                                 !.R = 5, !.SEGS = 3, !.cmds = {"SEEK","PAUSE"}, !.seek = {1}]
       [] Scenario = "hires"     -> [base EXCEPT !.tr = <<Tr(5,2,"ok")>>, !.q = <<1>>, !.R = 4, !.B = <<1,3>>, !.split = TRUE, !.cmds = {"PAUSE","PLAY"}]
       [] Scenario = "fault"     -> [base EXCEPT !.cmds = {"PAUSE","PLAY","SEEK"}, !.faults = 1, !.xruns = 1]
       [] Scenario = "faults"    -> [base EXCEPT !.cmds = {"ROUTE","PLAY"}, !.faults = 2, !.xruns = 0, !.q = <<1>>]
       [] Scenario = "quit"      -> [base EXCEPT !.cmds = {"INSERT","REMOVE","SEEK","QUIT"}]
T(t)  == SC.tr[t]
R     == SC.R
SEGS  == SC.SEGS
CH    == SC.CH             \* frames in one write, by decode and by audio
LOW   == 1                 \* STARVE_MS
MAXF  == 3                 \* MAX_FAILS
Min(x, y) == IF x < y THEN x ELSE y
Max(x, y) == IF x > y THEN x ELSE y

Nil == [t |-> 0, o |-> 0, p |-> -1]
NoSeg == [start |-> 0, rate |-> 0, fresh |-> FALSE, t |-> 0, base |-> 0, dur |-> -1]
NoPub == [gen |-> 0, seg |-> 0, played |-> 0]

(* ------------------------------ eng_queue.c -------------------------------- *)
QNext(qq, i) == IF i + 1 < Len(qq) THEN i + 1 ELSE -1    \* eng_q_next, repeat off
RefIns(x, at) == IF x >= at THEN x + 1 ELSE x            \* eng_q_insert, one item
RefDel(x, i) == IF x = i THEN -1 ELSE IF x > i THEN x - 1 ELSE x   \* eng_q_remove

Seg(mm, k) == mm.seg[k % SEGS]
Err(gg, cond, name) == IF cond THEN [gg EXCEPT !.err = @ \cup {name}] ELSE gg

(* where(): the position that is shown. lk is held *)
Where == IF m.hold >= 0 THEN m.hold
         ELSE IF m.pub.gen # m.jobSeq \/ m.now.rate = 0 THEN m.now.base
         ELSE IF m.pub.seg + 1 = m.nctl \/ m.nctl = 0 THEN m.now.base + m.pub.played
         ELSE IF m.pub.seg + 1 > m.nctl THEN m.now.dur ELSE m.now.base

Init ==
  /\ m = [head |-> 0, tail |-> 0, eof |-> FALSE, keep |-> 0, sleepy |-> 0,
          ring |-> [i \in 0..R-1 |-> Nil], seg |-> [i \in 0..SEGS-1 |-> NoSeg],
          npush |-> 0, nheard |-> 0, nctl |-> 0, gen |-> 0,
          cutReq |-> FALSE, cutRes |-> 0, cutSeg |-> 0, cutAt |-> 0,
          aReq |-> [n |-> 0, mode |-> "PARK"], aAck |-> 0, aRewind |-> 0, aShort |-> FALSE,
          flags |-> {}, pub |-> NoPub,
          q |-> SC.q, cur |-> SC.s, decIdx |-> -1, endX |-> -1,
          segq |-> [i \in 0..SEGS-1 |-> -1], segx |-> [i \in 0..SEGS-1 |-> -1],
          dirty |-> FALSE, st |-> "STOPPED", hold |-> 0, now |-> NoSeg,
          job |-> [type |-> "NONE", ms |-> 0], jobSeq |-> 0, jobDone |-> 0,
          cmds |-> <<[t |-> "PLAY", v |-> 0]>>, notes |-> <<>>, newq |-> 0, quit |-> FALSE,
          sigA |-> 0, sigD |-> 0, sigC |-> 1]
  /\ o = [st |-> "CLOSED", buf |-> <<>>, faults |-> SC.faults, xruns |-> SC.xruns]
  /\ a = [pc |-> "top", gen |-> 0, req |-> 0, sw |-> 0, hs |-> 0, heard |-> 0, started |-> FALSE,
          ended |-> FALSE, parked |-> TRUE, n |-> 0, res |-> "", bad |-> 0]
  /\ d = [pc |-> "top", ret |-> "", phase |-> "IDLE", job |-> 0, open |-> 0, id |-> 0, pos |-> 0, made |-> 0,
          began |-> 0, fails |-> 0, first |-> FALSE, ms |-> 0, k |-> 0, n |-> 0, low |-> 0]
  /\ c = [pc |-> "top", cont |-> "", contJ |-> "", contS |-> "", contG |-> "", go |-> FALSE, goIdx |-> -1, goMs |-> 0,
          need |-> TRUE, ended |-> FALSE, cmd |-> [t |-> "", v |-> 0], un |-> 0, s |-> "", ms |-> 0, play |-> FALSE,
          retry |-> "off", fails |-> 0]
  /\ ui = [left |-> N, pend |-> ""]
  /\ g = [err |-> {}, hpos |-> 0, last |-> <<0, 0>>, place |-> <<0, 0>>, lossy |-> FALSE, mute |-> TRUE,
          due |-> 0, dueOn |-> FALSE, edited |-> FALSE]

NewqWaits == ui.pend = "NEWQ" \/ \E i \in 1..Len(m.cmds) : m.cmds[i].t = "NEWQ"

(* ================================ device =================================== *)

(* Out_delay etc. see what is left in o.buf. One frame reaches the ears.       *)
SinkPlay ==
  /\ o.st = "RUNNING" /\ o.buf # <<>>
  /\ LET f == Head(o.buf)
         l == g.last
         seam == l[1] = 0 \/ (f.t = l[1] /\ f.o = l[2]) \/ (f.o = 0 /\ l[2] = T(l[1]).len)
         g1 == Err(g, f.gen # m.jobSeq \/ g.mute, "old_sound")
         g2 == Err(g1, ~g.lossy /\ f.p # g.hpos, "gap_or_repeat")
         g3 == Err(g2, ~g.lossy /\ ~seam, "bad_seam")
     IN g' = [g3 EXCEPT !.hpos = f.p + 1, !.last = <<f.t, f.o + 1>>, !.place = <<f.t, f.o + 1>>,
                            !.due = IF f.t = @ \/ (l[1] \notin {0, f.t} /\ ~NewqWaits) THEN 0 ELSE @]
  /\ o' = [o EXCEPT !.buf = Tail(@)]
  /\ UNCHANGED <<m, a, d, c, ui>>

(* ================================ audio ==================================== *)

RECURSIVE HsAdv(_, _, _, _)
HsAdv(mm, sw, h, hs) == IF hs + 1 < mm.npush /\ hs + 1 <= sw /\ h > Seg(mm, hs + 1).start THEN HsAdv(mm, sw, h, hs + 1) ELSE hs

(* engine.c:a_publish. The sequence counter of words_put/words_get is one step here. *)
Publish(mm, aa, ahead) ==
  LET h  == mm.tail - ahead
      hs == HsAdv(mm, aa.sw, h, aa.hs)
      nh == IF hs # aa.hs \/ h > aa.heard THEN h ELSE aa.heard
  IN IF mm.npush = 0 \/ mm.nheard = 0 THEN [m |-> mm, a |-> aa]
     ELSE [a |-> [aa EXCEPT !.hs = hs, !.heard = nh],
           m |-> [mm EXCEPT !.pub = [gen |-> aa.gen, seg |-> hs, played |-> nh - Seg(mm, hs).start],
                            !.nheard = IF hs # aa.hs THEN hs + 1 ELSE @,
                            !.sigC = IF hs # aa.hs THEN 1 ELSE @]]

RECURSIVE SwBack(_, _, _, _)
SwBack(mm, t, hs, sw) == IF sw > hs /\ t < Seg(mm, sw).start THEN SwBack(mm, t, hs, sw - 1) ELSE sw

(* engine.c:a_rewind. miss: frames that could not be given back *)
Rewind(mm, aa, n0) ==
  LET n1    == Min(n0, mm.tail - aa.heard)
      room  == R - (mm.head - mm.tail)
      safe  == IF Fix("rewind") THEN Min(n1, Max(room - CH, Min(mm.keep, room))) ELSE Min(n1, room)
      n2    == IF Mut("no_rewind") THEN 0 ELSE IF Mut("no_room") THEN n1 ELSE safe
      t     == mm.tail - n2
  IN [m |-> [mm EXCEPT !.tail = t, !.aShort = @ \/ safe < n1],
      a |-> [aa EXCEPT !.sw = SwBack(mm, t, aa.hs, aa.sw)],
      miss |-> IF Fix("rewind") THEN n1 - safe ELSE 0]

(* engine.c:a_cut. decode sleeps until the answer, so this is one step *)
DoCut(mm) ==
  IF ~a.ended /\ ((a.sw < mm.cutSeg /\ mm.cutAt >= mm.tail) \/ Mut("cut_late"))
  THEN [mm EXCEPT !.cutReq = FALSE, !.cutRes = 1, !.head = mm.cutAt, !.npush = mm.cutSeg, !.eof = FALSE, !.sigD = 1]
  ELSE [mm EXCEPT !.cutReq = FALSE, !.cutRes = 2, !.sigD = 1]

Delay == IF o.st = "RUNNING" THEN Len(o.buf) ELSE 0         \* out_delay
ATo(aa, l) == [aa EXCEPT !.pc = l, !.res = ""]     \* forget scratch values

(* a_step, up to the first blocking call. Folded into the look at a_req before it: it only reads *)
StepTo(aa) ==
  LET n == m.head - m.tail
      nx == Seg(m, aa.sw + 1)
      bound == IF aa.sw + 1 < m.npush THEN Min(n, nx.start - m.tail) ELSE n
      Full(k) == m.npush + 1 - (IF k > 0 THEN k - 1 ELSE 0) > SEGS
      full == Full(m.nctl)
      wait == /\ ~m.eof /\ n < SC.PRE[Seg(m, aa.sw).rate] /\ ~full
              /\ (Fix("prewake") => aa.sw + 1 = m.npush)
  IN IF m.npush = 0 \/ n = 0
     THEN IF m.eof THEN [aa EXCEPT !.pc = "finish", !.res = "end"]
          ELSE IF Fix("tiny") /\ aa.started /\ Full(m.nheard) THEN [aa EXCEPT !.pc = "finish", !.res = "full"]
          ELSE IF aa.started THEN [aa EXCEPT !.pc = "starve2", !.n = Min(Delay, m.tail - aa.heard)] ELSE ATo(aa, "sleep")
     ELSE IF aa.sw + 1 < m.npush /\ nx.start = m.tail
     THEN IF nx.fresh /\ aa.started THEN [aa EXCEPT !.pc = "finish", !.res = "fresh"]
          ELSE ATo([aa EXCEPT !.sw = @ + 1], "top")
     ELSE IF ~aa.started THEN ATo(aa, IF wait THEN "sleep" ELSE "start")
     ELSE [aa EXCEPT !.pc = "write", !.n = Min(bound, CH)]

(* engine.c:a_request *)
DoReq ==
  LET r  == m.aReq
      a0 == [a EXCEPT !.req = r.n]
      a1 == IF m.gen # a.gen THEN [a0 EXCEPT !.gen = m.gen, !.sw = 0, !.hs = 0, !.heard = 0, !.ended = FALSE] ELSE a0
  IN IF r.n = a.req
     THEN a' = (IF a.parked THEN ATo(a, "sleep") ELSE StepTo(a)) /\ UNCHANGED m
     ELSE IF r.mode = "PARK"
     THEN LET a2 == [a1 EXCEPT !.parked = TRUE, !.started = FALSE, !.pc = "sleep"]
              rw == Rewind([m EXCEPT !.aRewind = 0], a2, m.aRewind - 1)
              pb == IF m.aRewind > 0 THEN Publish(rw.m, rw.a, rw.miss) ELSE [m |-> m, a |-> a2]
          IN /\ a' = pb.a
             /\ m' = [pb.m EXCEPT !.aAck = r.n, !.sigC = 1]
     ELSE a' = [a1 EXCEPT !.parked = FALSE, !.bad = 0, !.pc = "top"] /\ UNCHANGED m

ATop ==   \* audio_main
  /\ a.pc = "top"
  /\ IF m.quit THEN a' = [a EXCEPT !.pc = "exit"] /\ UNCHANGED m
     ELSE IF m.cutReq THEN m' = DoCut(m) /\ a' = [a EXCEPT !.pc = "req"]
     ELSE DoReq
  /\ UNCHANGED <<o, d, c, ui, g>>
AReq == a.pc = "req" /\ DoReq /\ UNCHANGED <<o, d, c, ui, g>>

ASleep == \* eng_sig_wait(&sa, -1) in audio_main and a_step
  /\ a.pc = "sleep" /\ m.sigA = 1
  /\ m' = [m EXCEPT !.sigA = 0] /\ a' = [a EXCEPT !.pc = "top"]
  /\ UNCHANGED <<o, d, c, ui, g>>

(* out_finish blocks until all is played or a halt comes; then the look at a_req *)
AFinish ==
  /\ a.pc = "finish"
  /\ ~a.started \/ o.st # "RUNNING" \/ o.buf = <<>>
  /\ o' = IF a.started /\ o.st = "RUNNING" THEN [o EXCEPT !.st = "CLOSED"] ELSE o
  /\ LET a1 == [a EXCEPT !.started = FALSE]
         pb == Publish(m, a1, 0)
     IN IF m.aReq.n # a.req THEN a' = ATo(a1, "top") /\ UNCHANGED m
        ELSE IF a.res = "full" THEN a' = ATo(pb.a, "top") /\ m' = pb.m   \* the fix "tiny"
        ELSE IF a.res = "fresh"
        THEN a' = ATo([pb.a EXCEPT !.sw = @ + 1], "top") /\ m' = pb.m
        ELSE /\ a' = ATo([pb.a EXCEPT !.ended = TRUE, !.parked = TRUE], "top")
             /\ m' = [pb.m EXCEPT !.flags = @ \cup {"ENDED"}, !.sigC = 1]
  /\ UNCHANGED <<d, c, ui, g>>

AStart == \* a_start: out_start. A halt while it arms shows as "a_req changed" in AStarted
  /\ a.pc = "start"
  /\ \/ /\ o' = IF o.st = "FAULT" THEN o ELSE [o EXCEPT !.st = "RUNNING"]
        /\ a' = [a EXCEPT !.pc = "started", !.res = IF o.st = "FAULT" THEN "fault" ELSE "ok"]
        /\ UNCHANGED g
     \/ /\ o.faults > 0 /\ o.st # "FAULT"
        /\ o' = [o EXCEPT !.st = "FAULT", !.buf = <<>>, !.faults = @ - 1]
        /\ a' = [a EXCEPT !.pc = "started", !.res = "fault"]
        /\ g' = [g EXCEPT !.lossy = TRUE]
  /\ UNCHANGED <<m, d, c, ui>>

Fail(aa) == /\ a' = ATo([aa EXCEPT !.started = FALSE, !.parked = TRUE], "top")   \* a_fail
            /\ m' = [m EXCEPT !.flags = @ \cup {"FAILED"}, !.sigC = 1]

AStarted ==
  /\ a.pc = "started"
  /\ IF m.aReq.n # a.req THEN a' = ATo(a, "top") /\ UNCHANGED m
     ELSE IF a.res = "fault" THEN Fail(a)
     ELSE LET first == m.nheard = 0
              a1 == [ATo(a, "top") EXCEPT !.started = TRUE,
                              !.hs = IF Fix("empty") /\ first THEN a.sw ELSE @,
                              !.heard = IF Fix("empty") /\ first THEN m.tail ELSE @]
              m1 == [m EXCEPT !.nheard = IF @ < a1.sw + 1 /\ a1.sw = a1.hs THEN a1.sw + 1 ELSE @]
              pb == Publish(m1, a1, 0)
          IN a' = pb.a /\ m' = [pb.m EXCEPT !.flags = @ \cup {"STARTED"}, !.sigC = 1]
  /\ UNCHANGED <<o, d, c, ui, g>>

AWrite == \* out_write: waits for space; the ring is read during the call
  /\ a.pc = "write"
  /\ \/ /\ o.st = "RUNNING" /\ Len(o.buf) + a.n <= SC.B[Seg(m, a.sw).rate]
        /\ LET fr(i) == [t |-> m.ring[(m.tail + i - 1) % R].t, o |-> m.ring[(m.tail + i - 1) % R].o,
                         p |-> m.tail + i - 1, gen |-> a.gen]
               badp == \E i \in 1..a.n : m.ring[(m.tail + i - 1) % R].p # m.tail + i - 1
           IN /\ o' = [o EXCEPT !.buf = @ \o [i \in 1..a.n |-> fr(i)]]
              /\ g' = Err(g, badp, "overrun")
        /\ a' = [a EXCEPT !.pc = "wrote"]
     \/ /\ o.st # "RUNNING"
        /\ a' = [a EXCEPT !.pc = "wrfail", !.res = IF o.st = "FAULT" THEN "fault" ELSE "again"]
        /\ UNCHANGED <<o, g>>
     \/ /\ o.st = "RUNNING" /\ o.faults > 0      \* the device is gone: what it held is lost
        /\ o' = [o EXCEPT !.st = "FAULT", !.buf = <<>>, !.faults = @ - 1]
        /\ a' = [a EXCEPT !.pc = "wrfail", !.res = "fault"]
        /\ g' = [g EXCEPT !.lossy = TRUE]
     \/ /\ o.st = "RUNNING" /\ o.xruns > 0 /\ o.buf = <<>> /\ g.last[1] # 0   \* ran dry
        /\ o' = [o EXCEPT !.st = "CLOSED", !.xruns = @ - 1]
        /\ a' = [a EXCEPT !.pc = "wrfail", !.res = "again"]
        /\ UNCHANGED g
  /\ UNCHANGED <<m, d, c, ui>>

AWrFail == \* a_step after out_write < 0, a_again
  /\ a.pc = "wrfail"
  /\ IF m.aReq.n # a.req THEN a' = ATo([a EXCEPT !.started = FALSE], "top") /\ UNCHANGED m
     ELSE IF a.res = "again" /\ o.st = "CLOSED" /\ a.bad + 1 < 5
     THEN a' = ATo([a EXCEPT !.started = FALSE, !.bad = @ + 1], "top") /\ UNCHANGED m
     ELSE Fail(a)
  /\ UNCHANGED <<o, d, c, ui, g>>

AWrote ==  \* a_step: atomic_store(&tail)
  /\ a.pc = "wrote"
  /\ m' = [m EXCEPT !.tail = @ + a.n] /\ a' = [a EXCEPT !.pc = "wake", !.bad = 0]
  /\ UNCHANGED <<o, d, c, ui, g>>

AWake ==   \* a_wake_decode, then out_delay of a_ahead (they do not touch the same things)
  /\ a.pc = "wake"
  /\ m' = IF m.sleepy > 0 /\ m.head - m.tail < m.sleepy THEN [m EXCEPT !.sleepy = 0, !.sigD = 1] ELSE m
  /\ a' = [a EXCEPT !.n = Min(Delay, m.tail - a.heard), !.pc = "ahead"]
  /\ UNCHANGED <<o, d, c, ui, g>>

AAhead ==  \* a_ahead: the look at a_req after out_delay
  /\ a.pc = "ahead"
  /\ LET pb == Publish(m, a, a.n)
     IN IF m.aReq.n # a.req /\ ~Mut("ahead_unchecked") THEN a' = ATo(a, "top") /\ UNCHANGED m
        ELSE a' = ATo(pb.a, "top") /\ m' = pb.m
  /\ UNCHANGED <<o, d, c, ui, g>>

(* a_starve. Its out_delay is folded into StepTo *)
AStarve2 == /\ a.pc = "starve2"
            /\ LET pb == Publish(m, a, a.n)
               IN IF m.aReq.n # a.req THEN a' = ATo(a, "top") /\ UNCHANGED m
                  ELSE a' = ATo(pb.a, IF a.n > LOW THEN "twait" ELSE "starve3") /\ m' = pb.m
            /\ UNCHANGED <<o, d, c, ui, g>>
(* The timed wait ends by a post, or when the output has played down to LOW *)
ATwait == /\ a.pc = "twait" /\ (m.sigA = 1 \/ o.st # "RUNNING" \/ Len(o.buf) <= LOW)
          /\ m' = [m EXCEPT !.sigA = 0] /\ a' = ATo(a, "top")
          /\ UNCHANGED <<o, d, c, ui, g>>
AStarve3 == /\ a.pc = "starve3"   \* out_halt by the audio thread itself
            /\ a' = [a EXCEPT !.n = Delay, !.pc = "starve4"]
            /\ o' = [o EXCEPT !.buf = <<>>, !.st = IF @ = "FAULT" THEN @ ELSE "CLOSED"]
            /\ UNCHANGED <<m, d, c, ui, g>>
AStarve4 == /\ a.pc = "starve4"
            /\ LET a1 == ATo([a EXCEPT !.started = FALSE], "top")
                   rw == Rewind(m, a1, a.n)
                   pb == Publish(rw.m, rw.a, rw.miss)
               IN IF Fix("starve") /\ m.aReq.n # a.req THEN a' = rw.a /\ m' = rw.m
                  ELSE a' = pb.a /\ m' = [pb.m EXCEPT !.flags = @ \cup {"STARVED"}, !.sigC = 1]
            /\ UNCHANGED <<o, d, c, ui, g>>

Audio == ATop \/ AReq \/ ASleep \/ AFinish \/ AStart \/ AStarted \/ AWrite \/ AWrFail
         \/ AWrote \/ AWake \/ AAhead \/ AStarve2 \/ ATwait \/ AStarve3 \/ AStarve4

(* ================================ decode =================================== *)

JobWaiting == m.jobSeq # d.job
DTo(dd, l) == [dd EXCEPT !.pc = l, !.low = 0, !.ms = 0, !.ret = "", !.k = 0, !.first = FALSE,   \* forget scratch values
                          !.id = IF dd.phase = "READ" THEN @ ELSE 0]
AddNote(mm, n) == [mm EXCEPT !.notes = Append(@, n), !.sigC = 1]   \* add_note

Left(dd) == IF dd.open = 0 THEN 0 ELSE T(dd.open).len - dd.pos

(* d_space: the fill level against the free space. It follows the looks at job_seq and plan_dirty *)
FillTest(dd) ==
  LET max == R - m.keep
      low == IF max \div 2 + dd.n > max THEN max - dd.n ELSE max \div 2
  IN IF m.head - m.tail + dd.n <= max \/ Mut("no_space") THEN d' = [dd EXCEPT !.pc = "fill", !.ret = ""] /\ UNCHANGED m
     ELSE /\ m' = IF Mut("no_recheck") THEN m ELSE [m EXCEPT !.sleepy = low + 1]
          /\ d' = [dd EXCEPT !.pc = "space2", !.low = low, !.ret = ""]

(* decode_main: switch (D->phase). d_read goes on to d_space; its second look at the same things is folded in *)
Dispatch(dd) ==
  CASE dd.phase = "READ" /\ Left(dd) > 0 -> FillTest([dd EXCEPT !.n = Min(Left(dd), CH), !.ret = ""])
    [] dd.phase = "READ" /\ Left(dd) = 0 -> d' = DTo(dd, "read") /\ UNCHANGED m
    [] dd.phase = "NEXT" -> d' = DTo(dd, "adv") /\ UNCHANGED m
    [] OTHER             -> d' = DTo(dd, "sleep") /\ UNCHANGED m

DTop ==    \* decode_main
  /\ d.pc = "top"
  /\ IF m.quit THEN d' = [d EXCEPT !.pc = "exit", !.open = 0] /\ UNCHANGED m
     ELSE IF JobWaiting
     THEN LET j == m.job      \* d_job: its lock section, then job_done. Nobody looks at the ring meanwhile
              d0 == [d EXCEPT !.job = m.jobSeq, !.fails = 0, !.phase = "IDLE", !.k = 0]
          IN /\ m' = [m EXCEPT !.job = [type |-> "NONE", ms |-> 0], !.dirty = FALSE,
                               !.decIdx = IF j.type = "OPEN" THEN m.cur ELSE -1,
                               !.head = 0, !.tail = 0, !.eof = FALSE, !.keep = 0, !.npush = 0, !.nheard = 0, !.nctl = 0,
                               !.ring = [i \in 0..R-1 |-> Nil], !.seg = [i \in 0..SEGS-1 |-> NoSeg],
                               !.gen = m.jobSeq, !.jobDone = m.jobSeq, !.sigC = 1]
             /\ d' = IF j.type = "OPEN" THEN [DTo(d0, "adv") EXCEPT !.first = TRUE, !.ms = j.ms]
                     ELSE DTo([d0 EXCEPT !.open = 0, !.pos = 0, !.made = 0, !.began = 0], "top")
     ELSE IF m.dirty THEN d' = [d EXCEPT !.pc = "check", !.ret = "disp", !.k = 0] /\ UNCHANGED m
     ELSE Dispatch(d)
  /\ g' = IF ~m.quit /\ JobWaiting THEN [g EXCEPT !.hpos = 0, !.last = <<0, 0>>] ELSE g
  /\ UNCHANGED <<o, a, c, ui>>

DSleep == /\ d.pc = "sleep" /\ m.sigD = 1
          /\ m' = [m EXCEPT !.sigD = 0] /\ d' = [d EXCEPT !.pc = "top"]
          /\ UNCHANGED <<o, a, c, ui, g>>

(* d_check. Gives the segment to cut from, or -1. n is n_push *)
RECURSIVE Scan(_, _)
Scan(k, n) ==
  IF k < n THEN IF m.segq[(k-1) % SEGS] < 0 THEN -1
                ELSE IF QNext(m.q, m.segq[(k-1) % SEGS]) # m.segx[k % SEGS] THEN k ELSE Scan(k + 1, n)
  ELSE IF d.phase # "END" \/ m.segq[(n-1) % SEGS] < 0 \/ QNext(m.q, m.segq[(n-1) % SEGS]) = m.endX THEN -1 ELSE k

(* Where d_check returns 0 to *)
Back(dd) == IF dd.ret = "space" THEN [dd EXCEPT !.pc = "space1", !.k = 0]
            ELSE IF dd.ret = "attach" THEN [dd EXCEPT !.pc = "attach2", !.k = 0]
            ELSE [dd EXCEPT !.pc = "disp", !.k = 0]
DDisp == d.pc = "disp" /\ Dispatch(d) /\ UNCHANGED <<o, a, c, ui, g>>

DCheck ==  \* d_check: one lock section, then d_cut asks. d.k > 0: "again"
  /\ d.pc = "check"
  /\ LET n == m.npush
         k0 == IF d.k > 0 THEN d.k ELSE IF m.nctl > 0 THEN m.nctl ELSE 1
         k == IF (d.k = 0 /\ (~m.dirty \/ d.phase = "IDLE")) \/ n = 0 THEN -1 ELSE Scan(k0, n)
         at == IF k < n THEN Min(m.head, Seg(m, k).start) ELSE m.head
         m1 == IF d.k = 0 THEN [m EXCEPT !.dirty = FALSE] ELSE m
     IN IF k < 0 THEN m' = m1 /\ d' = Back(d)
        ELSE /\ m' = [m1 EXCEPT !.cutRes = 0, !.cutSeg = k, !.cutAt = at, !.cutReq = TRUE, !.sigA = 1]
             /\ d' = [d EXCEPT !.pc = "cutwait", !.k = k]
  /\ UNCHANGED <<o, a, c, ui, g>>

DCutWait == \* d_cut: sleeps on sd, so it may eat a post that was meant for something else
  /\ d.pc = "cutwait" /\ (m.cutRes # 0 \/ m.quit)
  /\ \E v \in (IF Fix("sdpost") THEN {1} ELSE {0, m.sigD}) :
       IF m.cutRes = 1
       THEN /\ m' = [m EXCEPT !.sigD = v, !.decIdx = m.segq[(d.k-1) % SEGS]]
            /\ d' = DTo([d EXCEPT !.phase = "NEXT", !.fails = 0], IF d.ret = "disp" THEN "disp" ELSE "top")
       ELSE /\ m' = [m EXCEPT !.sigD = v]
            /\ d' = IF d.k >= m.npush THEN Back(d) ELSE [d EXCEPT !.pc = "check", !.k = @ + 1]
  /\ UNCHANGED <<o, a, c, ui, g>>

(* d_advance: first lock section (next index) and the one that reads the id *)
Pick(mm) ==
  LET i == mm.decIdx IN
  IF i < 0 \/ i >= Len(mm.q) \/ d.fails >= MAXF
  THEN /\ m' = [mm EXCEPT !.eof = TRUE, !.sigA = 1]        \* d_end
       /\ d' = DTo([d EXCEPT !.phase = "END"], "top")
  ELSE m' = mm /\ d' = [d EXCEPT !.pc = "open", !.id = mm.q[i + 1]]
DAdv ==
  /\ d.pc = "adv"
  /\ LET i == IF d.first THEN m.decIdx ELSE IF m.decIdx < 0 THEN -1 ELSE QNext(m.q, m.decIdx)
     IN Pick([m EXCEPT !.decIdx = i, !.endX = i])
  /\ UNCHANGED <<o, a, c, ui, g>>
DPick == d.pc = "pick" /\ Pick(m) /\ UNCHANGED <<o, a, c, ui, g>>

DOpen ==   \* d_open, and what d_advance does when it fails
  /\ d.pc = "open"
  /\ LET t == T(d.id)
         p == Min(d.ms, t.len)
         nxt == [m EXCEPT !.decIdx = IF @ < 0 THEN -1 ELSE QNext(m.q, @)]
     IN IF t.bad = "lost" /\ d.open # 0
        THEN /\ m' = AddNote(m, [t |-> "LOST", id |-> d.id, gen |-> d.job])
             /\ d' = DTo([d EXCEPT !.open = 0, !.phase = "IDLE"], "top")
        ELSE IF t.bad \in {"open", "lost"}
        THEN /\ m' = AddNote(IF m.quit \/ JobWaiting THEN m ELSE nxt, [t |-> "ERROR", id |-> d.id, gen |-> d.job])
             /\ d' = [d EXCEPT !.open = 0, !.fails = @ + 1, !.ms = 0, !.pc = IF m.quit \/ JobWaiting THEN "top" ELSE "pick"]
        ELSE /\ UNCHANGED m
             /\ d' = [d EXCEPT !.open = d.id, !.pos = p, !.began = p, !.made = 0, !.pc = "attach"]
  /\ UNCHANGED <<o, a, c, ui, g>>

SlotFree == m.npush + 1 - (IF m.nctl > 0 THEN m.nctl - 1 ELSE 0) <= SEGS
DAttach == \* d_attach: waiting for a free slot
  /\ d.pc \in {"attach", "attach2"}
  /\ d' = IF d.pc = "attach" /\ (m.quit \/ JobWaiting) THEN DTo(d, "top")
          ELSE IF d.pc = "attach" /\ m.dirty THEN [d EXCEPT !.pc = "check", !.ret = "attach", !.k = 0]
          ELSE [d EXCEPT !.pc = IF SlotFree THEN "commit" ELSE "atsleep"]
  /\ UNCHANGED <<m, o, a, c, ui, g>>
DAtSleep == /\ d.pc = "atsleep" /\ m.sigD = 1
            /\ m' = [m EXCEPT !.sigD = 0] /\ d' = [d EXCEPT !.pc = "attach"]
            /\ UNCHANGED <<o, a, c, ui, g>>

DCommit == \* d_attach: fills the slot, lock section, n_push, then the N_OPENED note
  /\ d.pc = "commit"
  /\ LET n == m.npush
         t == T(d.id)
         kp == SC.KP[t.rate]
         keep == IF n > 0 /\ kp < m.keep /\ m.head # m.tail THEN m.keep ELSE kp
         s == [start |-> m.head, rate |-> t.rate, fresh |-> n > 0 /\ Seg(m, n-1).rate # t.rate,
               t |-> d.id, base |-> d.began, dur |-> t.len]
         m1 == [m EXCEPT !.keep = keep]
     IN IF n > 0 /\ QNext(m.q, m.segq[(n-1) % SEGS]) # m.endX
        THEN /\ m' = [m1 EXCEPT !.decIdx = m.segq[(n-1) % SEGS]]
             /\ d' = DTo([d EXCEPT !.phase = IF m.segq[(n-1) % SEGS] < 0 THEN "IDLE" ELSE "NEXT"], "top")
        ELSE LET m2 == [m1 EXCEPT !.seg[n % SEGS] = s, !.segq[n % SEGS] = m.decIdx, !.segx[n % SEGS] = m.endX,
                                  !.npush = n + 1, !.sigA = 1,
                                  !.now = IF d.first THEN s ELSE @,
                                  !.cur = IF d.first /\ (~Fix("deccur") \/ m.decIdx >= 0) THEN m.decIdx ELSE @]
                 \* N_OPENED only matters when an earlier file was skipped; else it is just a wake-up
             IN /\ m' = IF ~d.first THEN m2 ELSE IF d.fails = 0 THEN [m2 EXCEPT !.sigC = 1]
                        ELSE AddNote(m2, [t |-> "OPENED", id |-> d.id, gen |-> d.job])
                /\ d' = DTo([d EXCEPT !.phase = "READ"], "top")
  /\ UNCHANGED <<o, a, c, ui, g>>

DRead ==   \* d_read at the end of the track, or when the decoder fails
  /\ d.pc = "read"
  /\ g' = Err(g, d.open = 0, "closed_decoder")
  /\ LET er == AddNote(m, [t |-> "ERROR", id |-> d.id, gen |-> d.job])
         nx == DTo([d EXCEPT !.phase = "NEXT"], "top")
     IN IF d.open # 0 /\ T(d.open).bad = "read"
        THEN /\ m' = er
             /\ d' = IF Mut("read_closed") THEN [d EXCEPT !.fails = @ + 1, !.open = 0, !.pc = "top"] ELSE [nx EXCEPT !.fails = @ + 1, !.open = 0]
        ELSE IF d.made = 0 /\ d.began = 0 THEN m' = er /\ d' = [nx EXCEPT !.fails = @ + 1]
        ELSE UNCHANGED m /\ d' = nx
  /\ UNCHANGED <<o, a, c, ui>>

DSpace ==  \* d_space, top of its loop after a sleep
  /\ d.pc \in {"space", "space1"}
  /\ IF d.pc = "space" /\ (m.quit \/ JobWaiting) THEN d' = DTo(d, "top") /\ UNCHANGED m
     ELSE IF d.pc = "space" /\ m.dirty THEN d' = [d EXCEPT !.pc = "check", !.ret = "space", !.k = 0] /\ UNCHANGED m
     ELSE FillTest(d)
  /\ UNCHANGED <<o, a, c, ui, g>>
DSpace2 == \* d_space: looks at tail again after sleepy is set
  /\ d.pc = "space2"
  /\ IF Mut("no_recheck") THEN d' = [d EXCEPT !.pc = "spwait"] /\ m' = [m EXCEPT !.sleepy = d.low + 1]
     ELSE IF m.head - m.tail > d.low THEN d' = [d EXCEPT !.pc = "spwait"] /\ UNCHANGED m
     ELSE d' = [d EXCEPT !.pc = "space", !.low = 0] /\ m' = [m EXCEPT !.sleepy = 0]
  /\ UNCHANGED <<o, a, c, ui, g>>
DSpWait == /\ d.pc = "spwait" /\ m.sigD = 1
           /\ m' = [m EXCEPT !.sigD = 0, !.sleepy = 0] /\ d' = [d EXCEPT !.pc = "space", !.low = 0]
           /\ UNCHANGED <<o, a, c, ui, g>>

(* d_read: dec_read straight into the ring, or the memcpy of d_put. Then d_pushed moves head.
   Two steps where SC.split is TRUE, one where that race is not the subject *)
Filled(mm) == [mm EXCEPT !.ring = [i \in 0..R-1 |->
              IF \E j \in 0..d.n-1 : (m.head + j) % R = i
              THEN LET j == CHOOSE j \in 0..d.n-1 : (m.head + j) % R = i IN [t |-> d.open, o |-> d.pos + j, p |-> m.head + j]
              ELSE mm.ring[i]]]
DFill == /\ d.pc = "fill" /\ SC.split /\ m' = Filled(m) /\ d' = [d EXCEPT !.pc = "push"]
         /\ UNCHANGED <<o, a, c, ui, g>>
DPush ==   \* d_pushed
  /\ d.pc = (IF SC.split THEN "push" ELSE "fill")
  /\ LET old == m.head - m.tail
     IN m' = [(IF SC.split THEN m ELSE Filled(m)) EXCEPT !.head = @ + d.n,
                       !.sigA = IF m.npush > 0 /\ old < SC.PRE[Seg(m, m.npush - 1).rate] + SC.EXTRA THEN 1 ELSE @]
  /\ d' = [d EXCEPT !.pos = @ + d.n, !.made = @ + d.n, !.fails = IF d.made + d.n > 1 THEN 0 ELSE @, !.pc = "top"]
  /\ UNCHANGED <<o, a, c, ui, g>>

Decode == DTop \/ DDisp \/ DSleep \/ DCheck \/ DCutWait \/ DAdv \/ DPick \/ DOpen \/ DAttach \/ DAtSleep \/ DCommit
          \/ DRead \/ DSpace \/ DSpace2 \/ DSpWait \/ DFill \/ DPush

(* ================================ control ================================== *)

Goto(l) == [c EXCEPT !.pc = l]
(* Back in the command loop: forget scratch values *)
CTo(cc, l) == [cc EXCEPT !.pc = l, !.cont = "", !.contJ = "", !.contS = "", !.contG = "", !.un = 0, !.s = "", !.ms = 0, !.play = FALSE,
                         !.cmd = [t |-> "", v |-> 0], !.goIdx = IF cc.go THEN @ ELSE -1, !.goMs = IF cc.go THEN @ ELSE 0]
(* Return from c_go or c_start: to the command that waited, or to the loop *)
Ret(cc, l) == IF l = "do" THEN [CTo(cc, "do") EXCEPT !.cmd = cc.cmd] ELSE CTo(cc, l)
(* The first thing control_main finds to do. Looks that find nothing are folded: what comes later is posted on sc *)
Look(mm, cc) == IF mm.notes # <<>> THEN "notes" ELSE IF mm.newq = 0 /\ mm.nctl < mm.nheard THEN "heard"
                ELSE IF mm.newq = 0 /\ mm.flags # {} THEN "flags" ELSE IF mm.cmds # <<>> \/ cc.go THEN "cmds"
                ELSE IF cc.retry = "due" THEN "tail" ELSE "top"
Eat == IF Fix("scpost") THEN {1} ELSE {0, m.sigC}    \* a wait on sc for one answer may eat other posts

CTop ==    \* control_main: the look at c_n before the sleep
  /\ c.pc = "top" /\ c' = Goto(IF m.cmds # <<>> \/ c.retry = "due" THEN Look(m, c) ELSE "wait")
  /\ UNCHANGED <<m, o, a, d, ui, g>>
CWait ==   \* control_main: eng_sig_wait(&sc)
  /\ c.pc = "wait"
  /\ \/ c.retry = "due" /\ UNCHANGED m
     \/ m.sigC = 1 /\ m' = [m EXCEPT !.sigC = 0]
  /\ c' = Goto(Look(m, c))
  /\ UNCHANGED <<o, a, d, ui, g>>
CTimer == c.retry = "armed" /\ c' = [c EXCEPT !.retry = "due"] /\ UNCHANGED <<m, o, a, d, ui, g>>

CNotes ==  \* c_notes, one note
  /\ c.pc = "notes"
  /\ IF m.notes = <<>> THEN c' = Goto(Look(m, c)) /\ UNCHANGED m
     ELSE /\ m' = [m EXCEPT !.notes = Tail(@)]
          /\ LET n == Head(m.notes) IN
             c' = IF n.gen = m.jobSeq /\ n.t = "LOST" THEN [c EXCEPT !.pc = "stop1", !.cont = "lost"] ELSE c
  /\ UNCHANGED <<o, a, d, ui, g>>
CLost ==   \* c_notes after c_stop_audio
  /\ c.pc = "lost"
  /\ m' = [m EXCEPT !.hold = Where, !.st = "PAUSED"] /\ c' = CTo([c EXCEPT !.need = TRUE], "notes")
  /\ UNCHANGED <<o, a, d, ui, g>>

(* eng_remove took the current track out and C_CURGONE is not handled yet. In C: the counter curgone *)
CurGone == ui.pend = "CURGONE" \/ \E i \in 1..Len(m.cmds) : m.cmds[i].t = "CURGONE"
CHeard ==  \* c_heard, one segment
  /\ c.pc = "heard"
  /\ IF m.nctl < m.nheard
     THEN LET i == m.segq[m.nctl % SEGS]
              cu == IF i >= 0 THEN i ELSE m.cur
          IN /\ m' = [m EXCEPT !.now = Seg(m, m.nctl), !.hold = -1, !.cur = cu, !.nctl = @ + 1, !.sigD = 1]
             /\ c' = IF i >= 0 \/ (Fix("heardgone") /\ CurGone) THEN c ELSE [c EXCEPT !.go = TRUE, !.goIdx = QNext(m.q, cu), !.goMs = 0, !.pc = "flags"]
     ELSE c' = Goto(IF m.flags # {} THEN "flags" ELSE "cmds") /\ UNCHANGED m
  /\ UNCHANGED <<o, a, d, ui, g>>

QueueEnd(mm) == [mm EXCEPT !.hold = 0, !.st = "STOPPED"]   \* c_queue_end
CFlags ==  \* c_flags
  /\ c.pc = "flags"
  /\ LET f == m.flags
         m1 == [m EXCEPT !.flags = {}, !.st = IF f \cap {"STARTED","STARVED"} # {} /\ @ \in {"LOADING","PLAYING"}
                                              THEN (IF "STARTED" \in f THEN "PLAYING" ELSE "LOADING") ELSE @]
     IN IF "ENDED" \in f THEN m' = QueueEnd(m1) /\ c' = [c EXCEPT !.ended = TRUE, !.need = TRUE, !.pc = "cmds"]
        ELSE m' = m1 /\ c' = IF "FAILED" \in f THEN [c EXCEPT !.pc = "stop1", !.cont = "failed"] ELSE Goto("cmds")
  /\ UNCHANGED <<o, a, d, ui, g>>
CFailed == \* c_flags after c_stop_audio. The 10 s that forget old failures are not modelled
  /\ c.pc = "failed"
  /\ c' = CTo([c EXCEPT !.fails = @ + 1, !.retry = IF c.fails = 0 THEN "armed" ELSE @], "cmds")
  /\ m' = [m EXCEPT !.st = IF c.fails = 0 THEN "LOADING" ELSE "PAUSED"]
  /\ UNCHANGED <<o, a, d, ui, g>>

CCmds ==   \* control_main: takes one command
  /\ c.pc = "cmds"
  /\ IF m.cmds = <<>> THEN UNCHANGED m /\ c' = IF c.go THEN [c EXCEPT !.pc = "go1", !.contG = "tail"] ELSE Goto(IF c.retry = "due" THEN "tail" ELSE "top")
     ELSE LET x == Head(m.cmds) IN
          /\ m' = [m EXCEPT !.cmds = Tail(@)]
          /\ c' = IF c.go /\ x.t \notin {"NEXT","SEEK","NEWQ"} THEN [c EXCEPT !.cmd = x, !.pc = "go1", !.contG = "do"]
                  ELSE [c EXCEPT !.cmd = x, !.pc = "do"]
  /\ UNCHANGED <<o, a, d, ui, g>>

(* c_run: after a fault the output is routed again first, and that may fail too. Then a_start finds the fault. *)
RunO == IF o.st # "FAULT" THEN UNCHANGED o
        ELSE \/ o' = [o EXCEPT !.st = "CLOSED"]
             \/ o.faults > 0 /\ o' = [o EXCEPT !.faults = @ - 1]
RunReq(mm) == [mm EXCEPT !.aReq = [n |-> @.n + 1, mode |-> "RUN"], !.sigA = 1]
Stop(l) == [c EXCEPT !.pc = "stop1", !.cont = l]

CDo ==     \* c_do, up to the first call that waits
  /\ c.pc = "do"
  /\ LET x == c.cmd
         s == m.st
         cu == IF c.go THEN c.goIdx ELSE m.cur
         playcur == IF c.ended /\ ~(Fix("newq") /\ m.newq > 0) THEN (IF m.q # <<>> THEN 0 ELSE -1) ELSE m.cur
         playms == IF m.hold < 0 THEN 0 ELSE m.hold
         nx == QNext(m.q, cu)
     IN CASE x.t = "PLAY" ->
               IF s = "STOPPED" \/ (s = "PAUSED" /\ c.need)
               THEN /\ m' = [m EXCEPT !.cur = playcur,
                                      !.decIdx = IF Fix("deccur") /\ c.ended /\ m.newq = 0 THEN -1 ELSE @]
                    /\ c' = [c EXCEPT !.pc = "start", !.ms = playms, !.play = TRUE, !.contS = "cmds"]
                    /\ g' = Err(g, s = "PAUSED" /\ ~g.lossy /\ ~g.edited /\ g.place[1] # 0
                                   /\ <<m.q[playcur + 1], playms>> # g.place, "place_lost")
               ELSE IF s = "PAUSED"
               THEN m' = RunReq([m EXCEPT !.st = "LOADING"]) /\ c' = CTo(c, "cmds") /\ g' = [g EXCEPT !.mute = FALSE]
               ELSE UNCHANGED <<m, g>> /\ c' = CTo(c, "cmds")
          [] x.t = "PAUSE" -> /\ UNCHANGED <<m, g>>
                              /\ c' = IF s \in {"PLAYING","LOADING"} THEN Stop("paused") ELSE CTo(c, "cmds")
          [] x.t = "STOP" -> /\ UNCHANGED <<m, g>> /\ c' = IF s = "STOPPED" THEN CTo(c, "cmds") ELSE Stop("stop_close")
          [] x.t = "NEXT" -> /\ UNCHANGED m /\ g' = [g EXCEPT !.dueOn = FALSE]
                             /\ c' = IF nx < 0 /\ s = "STOPPED" THEN CTo(c, "cmds")
                                     ELSE CTo([c EXCEPT !.go = TRUE, !.goIdx = nx, !.goMs = 0], "cmds")
          [] x.t = "SEEK" -> /\ UNCHANGED <<m, g>>
                             /\ c' = IF cu < 0 THEN CTo(c, "cmds") ELSE CTo([c EXCEPT !.go = TRUE, !.goIdx = cu, !.goMs = x.v], "cmds")
          [] x.t = "NEWQ" -> /\ UNCHANGED <<m, g>> /\ c' = IF s # "STOPPED" THEN Stop("newq_close") ELSE Goto("newq")
          [] x.t = "CURGONE" ->
               /\ m' = IF s = "STOPPED" THEN [m EXCEPT !.hold = 0] ELSE m
               /\ c' = IF s = "STOPPED" THEN CTo(c, "cmds") ELSE CTo([c EXCEPT !.go = TRUE, !.goIdx = m.cur, !.goMs = 0], "cmds")
               /\ g' = [g EXCEPT !.dueOn = s # "STOPPED" /\ g.due # 0]
          [] x.t = "RELEASE" -> UNCHANGED <<m, g>> /\ c' = Stop("release1")
          [] x.t = "ROUTE" -> UNCHANGED <<m, g>> /\ c' = [Stop("route") EXCEPT !.s = s, !.play = s \in {"PLAYING","LOADING"} /\ x.v = 1]
          [] x.t = "QUIT" -> UNCHANGED <<m, g>> /\ c' = Stop("quit")
  /\ IF c.cmd.t = "PLAY" /\ m.st = "PAUSED" /\ ~c.need THEN RunO ELSE UNCHANGED o
  /\ UNCHANGED <<a, d, ui>>

CPaused == /\ c.pc = "paused"                 \* c_do C_PAUSE after c_stop_audio
           /\ m' = [m EXCEPT !.hold = IF c.need THEN Where ELSE @, !.st = "PAUSED"] /\ c' = CTo(c, "cmds")
           /\ UNCHANGED <<o, a, d, ui, g>>
ToJob(t, ms, l) == [c EXCEPT !.pc = "job1", !.s = t, !.ms = ms, !.contJ = l]
CClose ==                                     \* C_STOP, C_NEWQ, C_RELEASE: c_job(J_CLOSE)
  /\ c.pc \in {"stop_close", "newq_close", "release1"}
  /\ c' = [c EXCEPT !.pc = "job1", !.s = "CLOSE", !.ms = Where,
                    !.contJ = CASE c.pc = "stop_close" -> "stopped" [] c.pc = "newq_close" -> "newq" [] OTHER -> "released"]
  /\ UNCHANGED <<m, o, a, d, ui, g>>
CClosed ==
  /\ c.pc \in {"stopped", "newq", "released"}
  /\ IF c.pc = "stopped" THEN m' = [m EXCEPT !.hold = 0, !.st = "STOPPED"] /\ c' = CTo([c EXCEPT !.need = TRUE], "cmds") /\ UNCHANGED g
     ELSE IF c.pc = "released"
     THEN /\ m' = [m EXCEPT !.hold = c.ms, !.st = IF @ = "STOPPED" THEN @ ELSE "PAUSED"]
          /\ c' = CTo([c EXCEPT !.need = TRUE], "cmds") /\ UNCHANGED g
     ELSE /\ m' = [m EXCEPT !.st = "STOPPED", !.hold = 0, !.now = NoSeg, !.newq = IF Fix("newq") THEN @ - 1 ELSE 0,
                            !.nctl = IF Fix("newqheard") THEN m.nheard ELSE @]
          /\ c' = CTo([c EXCEPT !.go = FALSE, !.ended = FALSE, !.need = TRUE], "cmds")
          /\ g' = [g EXCEPT !.dueOn = TRUE, !.place = <<0, 0>>]
  /\ UNCHANGED <<o, a, d, ui>>

CRoute ==  \* c_route after c_stop_audio: out_route, lock sections, then start, run or stay paused
  /\ c.pc = "route"
  /\ \E fail \in (IF o.faults > 0 THEN {TRUE, FALSE} ELSE {FALSE}) :
     LET ms == Where
         s == c.s
         need == c.need \/ m.now.rate = 0 \/ m.npush > m.nctl
         reset == ~(m.now.rate = 0 \/ m.npush > m.nctl) /\ (Fix("route") => ~c.need)
         m1 == [m EXCEPT !.hold = IF reset THEN -1 ELSE ms]
     IN /\ o' = [o EXCEPT !.st = IF fail THEN "FAULT" ELSE "CLOSED", !.faults = IF fail THEN @ - 1 ELSE @]
        /\ IF s = "STOPPED" THEN UNCHANGED m /\ c' = CTo([c EXCEPT !.fails = 0], "cmds") /\ UNCHANGED g
           ELSE IF fail \/ ~c.play THEN m' = [m1 EXCEPT !.st = "PAUSED"] /\ c' = CTo([c EXCEPT !.fails = 0, !.need = need], "cmds") /\ UNCHANGED g
           ELSE IF need THEN m' = m1 /\ c' = [c EXCEPT !.fails = 0, !.need = need, !.pc = "start", !.ms = ms, !.contS = "cmds"] /\ UNCHANGED g
           ELSE m' = RunReq([m1 EXCEPT !.st = "LOADING"]) /\ c' = CTo([c EXCEPT !.fails = 0], "cmds") /\ g' = [g EXCEPT !.mute = FALSE]
  /\ UNCHANGED <<a, d, ui>>

CQuit == /\ c.pc = "quit" /\ c' = Goto("exit")
         /\ m' = [m EXCEPT !.quit = TRUE, !.sigA = IF Mut("quit_no_post") THEN @ ELSE 1, !.sigD = 1]
         /\ UNCHANGED <<o, a, d, ui, g>>

CGo1 ==    \* c_go
  /\ c.pc = "go1"
  /\ LET i == IF c.goIdx < Len(m.q) THEN c.goIdx ELSE Len(m.q) - 1 IN
     IF Fix("newq") /\ m.newq > 0 THEN c' = Ret([c EXCEPT !.go = FALSE], c.contG) /\ UNCHANGED m
     ELSE IF m.st = "STOPPED"
     THEN /\ c' = Ret([c EXCEPT !.go = FALSE, !.ended = IF c.goIdx < 0 THEN @ ELSE FALSE], c.contG)
          /\ m' = IF c.goIdx < 0 THEN m
                  ELSE [m EXCEPT !.cur = i, !.hold = c.goMs, !.decIdx = IF Fix("deccur") THEN -1 ELSE @]
     ELSE /\ c' = [c EXCEPT !.go = FALSE, !.pc = "stop1", !.cont = "go2", !.s = m.st] /\ UNCHANGED m
  /\ UNCHANGED <<o, a, d, ui, g>>
CGo2 ==    \* c_go after c_stop_audio
  /\ c.pc = "go2"
  /\ LET i == IF c.goIdx < Len(m.q) THEN c.goIdx ELSE Len(m.q) - 1 IN
     IF Fix("newq") /\ m.newq > 0 THEN c' = Ret(c, c.contG) /\ UNCHANGED <<m, g>>
     ELSE IF c.goIdx < 0 THEN c' = ToJob("CLOSE", 0, "go3") /\ UNCHANGED <<m, g>>
     ELSE /\ m' = [m EXCEPT !.cur = i, !.decIdx = IF Fix("deccur") THEN -1 ELSE @]
          /\ c' = [c EXCEPT !.pc = "start", !.ms = c.goMs, !.play = c.s # "PAUSED", !.contS = c.contG]
          /\ g' = [g EXCEPT !.place = IF i >= 0 THEN <<m.q[i + 1], c.goMs>> ELSE <<0, 0>>]
  /\ UNCHANGED <<o, a, d, ui>>
CGo3 == /\ c.pc = "go3" /\ m' = QueueEnd(m) /\ c' = Ret([c EXCEPT !.ended = TRUE, !.need = TRUE], c.contG)
        /\ g' = Err(g, g.dueOn /\ g.due # 0, "wrong_track")
        /\ UNCHANGED <<o, a, d, ui>>

CStart ==  \* c_start, its lock section
  /\ c.pc = "start"
  /\ LET i == IF m.cur < 0 /\ m.q # <<>> THEN 0 ELSE m.cur
         id == IF i >= 0 THEN m.q[i + 1] ELSE 0
         m1 == [m EXCEPT !.cur = i, !.hold = c.ms, !.newq = IF Fix("newq") THEN @ ELSE 0, !.now = IF id # @.t THEN [NoSeg EXCEPT !.t = id] ELSE @]
     IN /\ g' = [Err(g, g.dueOn /\ g.due \notin {0, id}, "wrong_track") EXCEPT !.dueOn = FALSE, !.due = IF id = @ /\ ~NewqWaits THEN 0 ELSE @, !.place = IF id # 0 THEN <<id, c.ms>> ELSE @]
        /\ IF i < 0 THEN m' = [m1 EXCEPT !.st = "STOPPED"] /\ c' = Ret([c EXCEPT !.need = FALSE, !.ended = FALSE], c.contS)
           ELSE m' = m1 /\ c' = [ToJob("OPEN", c.ms, "start2") EXCEPT !.need = FALSE, !.ended = FALSE]
  /\ UNCHANGED <<o, a, d, ui>>
CStart2 == \* c_start after c_job
  /\ c.pc = "start2" /\ c' = Ret(c, c.contS)
  /\ m' = IF c.play THEN RunReq([m EXCEPT !.st = "LOADING"]) ELSE [m EXCEPT !.st = "PAUSED"]
  /\ g' = IF c.play THEN [g EXCEPT !.mute = FALSE] ELSE g
  /\ IF c.play THEN RunO ELSE UNCHANGED o
  /\ UNCHANGED <<a, d, ui>>

(* c_stop_audio: ask, silence, wait, count, wait *)
Park(mm) == [mm EXCEPT !.aReq = [n |-> @.n + 1, mode |-> "PARK"], !.sigA = 1]
Halted == [o EXCEPT !.buf = <<>>, !.st = IF @ = "FAULT" THEN @ ELSE "CLOSED"]
CStop1 == /\ c.pc = "stop1"
          /\ IF Mut("halt_first") THEN o' = Halted /\ c' = [c EXCEPT !.un = Delay, !.pc = "stop2"] /\ g' = [g EXCEPT !.mute = TRUE] /\ UNCHANGED m
             ELSE m' = Park(m) /\ c' = Goto("stop2") /\ UNCHANGED <<o, g>>
          /\ UNCHANGED <<a, d, ui>>
CStop2 == /\ c.pc = "stop2"
          /\ IF Mut("halt_first") THEN m' = Park(m) /\ c' = Goto("stop3") /\ UNCHANGED <<o, g>>
             ELSE o' = Halted /\ c' = [c EXCEPT !.un = Delay, !.pc = "stop3"] /\ g' = [g EXCEPT !.mute = TRUE] /\ UNCHANGED m
          /\ UNCHANGED <<a, d, ui>>
CStop3 == /\ c.pc = "stop3" /\ (m.aAck = m.aReq.n \/ Mut("no_ack"))
          /\ \E v \in Eat :
               m' = Park([m EXCEPT !.sigC = v, !.aShort = FALSE, !.aRewind = c.un + Delay + 1])
          /\ o' = Halted /\ c' = Goto(IF Mut("no_ack") THEN "stop5" ELSE "stop4")
          /\ UNCHANGED <<a, d, ui, g>>
(* The fix "catchup": look at n_heard again before anybody asks where() *)
RECURSIVE Catch(_)
Catch(mm) == IF mm.newq > 0 \/ mm.nctl >= mm.nheard \/ mm.segq[mm.nctl % SEGS] < 0 THEN mm
             ELSE Catch([mm EXCEPT !.now = Seg(mm, mm.nctl), !.hold = -1, !.cur = mm.segq[mm.nctl % SEGS], !.nctl = @ + 1, !.sigD = 1])
CStop4 == /\ c.pc = "stop4" /\ m.aAck = m.aReq.n
          /\ \E v \in Eat : LET m1 == [m EXCEPT !.sigC = v, !.flags = {}] IN m' = IF Fix("catchup") THEN Catch(m1) ELSE m1
          /\ c' = [c EXCEPT !.need = @ \/ m.aShort, !.retry = "off", !.pc = c.cont]
          /\ UNCHANGED <<o, a, d, ui, g>>
CStop5 == /\ c.pc = "stop5"                   \* only for the mutant no_ack
          /\ c' = [c EXCEPT !.need = @ \/ m.aShort, !.retry = "off", !.pc = c.cont]
          /\ UNCHANGED <<m, o, a, d, ui, g>>

CJob1 == /\ c.pc = "job1"                     \* c_job: lock section, post
         /\ m' = [m EXCEPT !.jobSeq = @ + 1, !.job = [type |-> c.s, ms |-> c.ms], !.notes = <<>>, !.sigD = 1]
         /\ c' = Goto("job2") /\ UNCHANGED <<o, a, d, ui, g>>
CJob2 == /\ c.pc = "job2" /\ m.jobDone = m.jobSeq
         /\ \E v \in Eat : m' = [m EXCEPT !.sigC = v]
         /\ c' = Goto(c.contJ) /\ UNCHANGED <<o, a, d, ui, g>>

CTail ==   \* control_main: c_retry (out_route, then run)
  /\ c.pc = "tail"
  /\ IF c.retry # "due" THEN UNCHANGED <<m, o, g>> /\ c' = Goto("top")
     ELSE /\ c' = [c EXCEPT !.retry = "off", !.pc = "top"]
          /\ \/ o' = [o EXCEPT !.st = "CLOSED"] /\ m' = RunReq(m) /\ g' = [g EXCEPT !.mute = FALSE]
             \/ o.faults > 0 /\ o' = [o EXCEPT !.faults = @ - 1] /\ m' = [m EXCEPT !.st = "PAUSED"] /\ UNCHANGED g
  /\ UNCHANGED <<a, d, ui>>

Control == CTop \/ CWait \/ CTimer \/ CNotes \/ CLost \/ CHeard \/ CFlags \/ CFailed \/ CCmds \/ CDo \/ CPaused \/ CClose \/ CClosed
           \/ CRoute \/ CQuit \/ CGo1 \/ CGo2 \/ CGo3 \/ CStart \/ CStart2 \/ CStop1 \/ CStop2 \/ CStop3 \/ CStop4 \/ CStop5
           \/ CJob1 \/ CJob2 \/ CTail

(* ================================ callers ================================== *)

Post(mm, t, v) ==  \* post(): only the last of several seeks counts
  LET n == Len(mm.cmds) IN
  IF t = "SEEK" /\ n > 0 /\ mm.cmds[n].t = "SEEK" THEN [mm EXCEPT !.cmds[n].v = v]
  ELSE [mm EXCEPT !.cmds = Append(@, [t |-> t, v |-> v]), !.sigC = IF Mut("no_post") THEN @ ELSE 1]
Use == ui' = [ui EXCEPT !.left = @ - 1]

(* Only control reads cmds, and only at these two places, so a post at any other time is the same as one here *)
Heeds == c.pc \in {"top", "wait", "cmds"}
UiCmd ==
  /\ ui.left > 0 /\ ui.pend = "" /\ Heeds /\ Use
  /\ \/ \E t \in SC.cmds \cap {"PLAY","PAUSE","STOP","NEXT","RELEASE"} : m' = Post(m, t, 0)
     \/ "SEEK" \in SC.cmds /\ \E v \in SC.seek : m' = Post(m, "SEEK", v)
     \/ "ROUTE" \in SC.cmds /\ \E v \in {0, 1} : m' = Post(m, "ROUTE", v)
  /\ UNCHANGED <<o, a, d, c, g>>
UiQuit == /\ "QUIT" \in SC.cmds /\ ui.pend = "" /\ Heeds /\ m' = Post(m, "QUIT", 0) /\ ui' = [left |-> 0, pend |-> "gone"]   \* eng_free
          /\ UNCHANGED <<o, a, d, c, g>>

UiInsert ==  \* eng_insert(at -2), then changed()
  /\ "INSERT" \in SC.cmds /\ ui.left > 0 /\ ui.pend = "" /\ Use /\ Len(m.q) < 4
  /\ LET at == m.cur + 1
         q1 == SubSeq(m.q, 1, at) \o <<3>> \o SubSeq(m.q, at + 1, Len(m.q))
         f(x) == RefIns(x, at)
         cu == f(m.cur)
     IN /\ m' = [m EXCEPT !.q = q1, !.cur = IF cu < 0 THEN 0 ELSE cu, !.decIdx = f(@), !.endX = f(@),
                       !.segq = [i \in 0..SEGS-1 |-> f(@[i])], !.segx = [i \in 0..SEGS-1 |-> f(@[i])],
                       !.dirty = TRUE, !.sigD = 1, !.sigC = 1]
        /\ c' = IF Fix("gorefs") THEN [c EXCEPT !.goIdx = f(@)] ELSE c     \* C today: go_idx is not in refs()
  /\ g' = [g EXCEPT !.edited = TRUE, !.due = 0, !.dueOn = FALSE]
  /\ UNCHANGED <<o, a, d>>
(* An edit acts at once, a command waits its turn, so the edit overtakes a "next" that was not handled yet.
   Which track is right is then open; RightTrack does not judge it. Nor when the next track is heard already *)
NextWaits == (c.pc = "do" /\ c.cmd.t = "NEXT") \/ \E i \in 1..Len(m.cmds) : m.cmds[i].t = "NEXT"
UiRemove ==  \* eng_remove. 00:07: C_CURGONE is posted after the lock section, the fix "heardgone" puts it inside
  /\ "REMOVE" \in SC.cmds /\ ui.left > 0 /\ ui.pend = ""
  /\ \E i \in {m.cur, m.cur + 1} \cap (0..Len(m.q)-1) :
       LET q1 == SubSeq(m.q, 1, i) \o SubSeq(m.q, i + 2, Len(m.q))
           f(x) == RefDel(x, i)
           cu == IF i = m.cur THEN (IF i < Len(q1) THEN i ELSE Len(q1) - 1) ELSE f(m.cur)
           Put(mm) == IF i = m.cur /\ Fix("heardgone") THEN Post(mm, "CURGONE", 0) ELSE mm
       IN /\ m' = Put([m EXCEPT !.q = q1, !.cur = cu, !.decIdx = f(@), !.endX = f(@),
                            !.segq = [j \in 0..SEGS-1 |-> f(@[j])], !.segx = [j \in 0..SEGS-1 |-> f(@[j])],
                            !.dirty = TRUE, !.sigD = 1, !.sigC = 1])
          /\ c' = IF Fix("gorefs") THEN [c EXCEPT !.goIdx = IF @ = i THEN cu ELSE f(@)] ELSE c
          /\ ui' = [left |-> ui.left - 1, pend |-> IF i = m.cur /\ ~Fix("heardgone") THEN "CURGONE" ELSE ""]
          /\ g' = [g EXCEPT !.edited = TRUE, !.dueOn = FALSE, !.due = IF i = m.cur /\ cu >= 0 /\ ~NextWaits /\ g.last[1] \in {0, m.q[i+1]} THEN q1[cu + 1] ELSE 0]
  /\ UNCHANGED <<o, a, d>>
UiSetQ ==    \* eng_set_queue. 00:07: C_NEWQ is posted after the lock section, the fix "newq" puts it inside
  /\ "SETQ" \in SC.cmds /\ ui.left > 0 /\ ui.pend = ""
  /\ LET m1 == [m EXCEPT !.q = SC.q2, !.cur = SC.s2, !.decIdx = -1, !.endX = -1, !.newq = IF Fix("newq") THEN @ + 1 ELSE 1,
                         !.hold = 0, !.segq = [j \in 0..SEGS-1 |-> -1], !.segx = [j \in 0..SEGS-1 |-> -1]]
     IN m' = IF Fix("newq") THEN [Post(m1, "NEWQ", 0) EXCEPT !.sigD = 1] ELSE m1
  /\ ui' = [left |-> ui.left - 1, pend |-> IF Fix("newq") THEN "" ELSE "NEWQ"]
  /\ g' = [g EXCEPT !.edited = TRUE, !.dueOn = FALSE, !.due = SC.q2[SC.s2 + 1]]
  /\ UNCHANGED <<o, a, d, c>>
UiPend ==
  /\ ui.pend \in {"CURGONE", "NEWQ"} /\ m' = [Post(m, ui.pend, 0) EXCEPT !.sigD = 1]
  /\ ui' = [ui EXCEPT !.pend = ""] /\ UNCHANGED <<o, a, d, c, g>>
Ui == UiCmd \/ UiQuit \/ UiInsert \/ UiRemove \/ UiSetQ

(* ================================ rules ==================================== *)

Gone == a.pc = "exit" /\ d.pc = "exit" /\ c.pc = "exit"
(* Every thread sleeps, no wake-up is on its way, and the device is silent.    *)
Asleep == /\ c.pc = "wait" /\ m.cmds = <<>> /\ m.sigC = 0 /\ c.retry = "off"
          /\ a.pc = "sleep" /\ m.sigA = 0
          /\ d.pc \in {"sleep", "atsleep", "spwait"} /\ m.sigD = 0
          /\ ui.pend = "" /\ ~(o.st = "RUNNING" /\ o.buf # <<>>)
(* End of a run. Anything else without a next step is a deadlock for TLC.      *)
Rest == (Gone \/ Asleep) /\ UNCHANGED vars

(* The audio thread has something to do and is not blocked in a call *)
AudioRuns == CASE a.pc = "sleep"  -> m.sigA = 1
               [] a.pc = "exit"   -> FALSE
               [] a.pc = "write"  -> o.st # "RUNNING" \/ Len(o.buf) + a.n <= SC.B[Seg(m, a.sw).rate]
               [] a.pc = "finish" -> ~a.started \/ o.st # "RUNNING" \/ o.buf = <<>>
               [] a.pc = "twait"  -> m.sigA = 1 \/ o.st # "RUNNING" \/ Len(o.buf) <= LOW
               [] OTHER           -> TRUE
Next == \/ SinkPlay \/ Audio \/ Rest
        \/ (Rt => ~AudioRuns) /\ (Decode \/ Control \/ Ui \/ UiPend)
Fair == WF_vars(SinkPlay) /\ WF_vars(Audio) /\ WF_vars(Decode) /\ WF_vars(Control) /\ WF_vars(UiPend)
Spec == Init /\ [][Next]_vars
FairSpec == Spec /\ Fair

Indices == /\ m.tail <= m.head /\ m.head - m.tail <= R /\ m.nctl <= m.nheard /\ m.nheard <= m.npush
           /\ m.npush - (IF m.nctl > 0 THEN m.nctl - 1 ELSE 0) <= SEGS
           /\ (a.gen = m.gen => a.hs <= a.sw)
NoOldSound    == "old_sound" \notin g.err       \* nothing of an old job, and nothing after a halt
NoOverrun     == "overrun" \notin g.err         \* audio reads the frame that belongs there
Gapless       == g.err \cap {"gap_or_repeat", "bad_seam"} = {}
NoClosedUse   == "closed_decoder" \notin g.err
RightTrack    == "wrong_track" \notin g.err     \* a new queue or a removed track starts the track it should
PlaceKept     == "place_lost" \notin g.err      \* play after a pause goes on where the listener was
(* The engine never claims that more was heard than was. lossy: a device failure threw frames away *)
NotAhead      == (a.gen = m.jobSeq /\ m.jobDone = m.jobSeq /\ ~g.lossy) => a.heard <= g.hpos
MuteIsMute    == g.mute => o.buf = <<>>
(* No lost wake-up: whoever sleeps has nothing to do *)
SettledWork   == Asleep => /\ m.notes = <<>> /\ m.flags = {} /\ m.nctl = m.nheard /\ m.jobSeq = m.jobDone
                           /\ m.st \in {"STOPPED", "PAUSED"}
(* and what is shown is what was heard *)
SettledShown  == (Asleep /\ ~g.lossy /\ ~g.edited /\ g.last[1] # 0) =>
                   /\ (c.ended => m.cur >= 0 /\ m.q[m.cur + 1] = g.last[1])
                   /\ (m.st = "PAUSED" => <<m.q[m.cur + 1], Where>> = g.place)

(* Liveness *)
Settles     == <>[](Asleep \/ Gone)
CmdsDone    == (m.cmds # <<>>) ~> (m.cmds = <<>> \/ c.pc = "exit")
StopsSoon   == (m.quit) ~> Gone
LastGood    == CHOOSE i \in 1..Len(SC.q) : T(SC.q[i]).bad \in {"ok"} /\ \A j \in i+1..Len(SC.q) : T(SC.q[j]).bad # "ok"
BadSkipped  == <>(g.last[1] = SC.q[LastGood])   \* only for runs without commands
=============================================================================
