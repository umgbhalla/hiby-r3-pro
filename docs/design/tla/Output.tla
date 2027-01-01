------------------------------- MODULE Output -------------------------------
(* Volume safety of app/core/output (output.c, out_alsa.c, out_mixer.c).
   CORE-SPEC.md section 4. Read Output.md first.

   The volume register is an ATTENUATION: 0 is the loudest, Q the quietest.
   Q stands for 255 and one step for the 8 register steps of STEP_UP.
   One tick is TICK_US (10 ms). One buffer chunk is a period of sound.

   Threads: "A" is the audio thread (out_start, out_write, out_finish). The
   others are control threads (out_halt, out_route, out_set_volume).
   Each action is one atomic step: a lock with the reads made under it, one
   ioctl, one atomic access. The code line it stands for is beside it.       *)
EXTENDS Integers, Sequences, FiniteSets, TLC

CONSTANTS
  Halters, Routers, Setters,  \* which control threads make which calls
  Tgts,       \* volumes the user may ask for (register values)
  Settle,     \* settle_ms in ticks
  Again,      \* AGAIN_US in ticks
  AgainFor,   \* AGAIN_FOR_US in ticks
  AgainSlow,  \* AGAIN_SLOW_US in ticks: the repeat after that
  JobMax,     \* the kernel's unmute job is done within so many ticks of a start
  BufMax,     \* chunks the kernel buffer holds (at least 2)
  Fail,       \* TRUE: every kernel call may fail
  Crash,      \* TRUE: a fatal signal or SIGKILL may come at any moment
  Dsd,        \* TRUE: starts may use late_ramp (DSD on the analog port)
  Prompt,     \* TRUE: code takes no time, only sleeping and waiting do
  ChunkT,     \* with Prompt: ticks one chunk plays
  HotMax,     \* with Prompt: ticks a wrong volume may be heard at most
  Mut         \* {}: the code. "old_...": a bug TLC found, since fixed.
              \* Anything else: a mutant

Q    == 3
Aud  == "A"
Ctl  == Halters \cup Routers \cup Setters
Thr  == {Aud} \cup Ctl
Ch   == {"L", "R"}
No   == "nobody"
Off  == -1

Old(f) == f \in Mut

VARIABLES
  T,    \* per thread: pc, return points, results
  O,    \* struct output
  D,    \* the kernel: registers, stream, unmute job
  C,    \* clocks and ghosts
  sig   \* the crash handler: none, s1, s2, s3, s4, dead

vars == <<T, O, D, C, sig>>

T0 == [pc |-> "idle", op |-> "", ret |-> "", er |-> FALSE, val |-> Q,
       fin |-> "", cont |-> "", to |-> "", k |-> "", why |-> "",
       slept |-> FALSE, on |-> FALSE, n |-> 0]

Alive == sig # "dead"
Min(a, b) == IF a < b THEN a ELSE b
Max(a, b) == IF a > b THEN a ELSE b

-----------------------------------------------------------------------------
(* The kernel *)

\* reg: the register. own: we wrote this value. q: our last write was 255 and no
\* port change came after it. rst: reset by a port change and not written since.
Write1(d, c, v) == [d EXCEPT !.reg[c] = v, !.own[c] = TRUE, !.q[c] = (v = Q),
                             !.rst = @ \ {c}]
\* es9028 table reload at a port switch: loudest, k07 section 4
Reset(d) == [d EXCEPT !.reg = [c \in Ch |-> 0], !.own = [c \in Ch |-> FALSE],
                      !.q = [c \in Ch |-> FALSE], !.rst = Ch]
\* r3pro_queue_mute_work: one job. START asks it to unmute, STOP to mute; the last
\* one wins while it has not begun. An underrun stops the stream too.
Queue(d, mute) == [d EXCEPT !.job = JobMax, !.mute = mute]
Start(d)  == Queue([d EXCEPT !.pcm = "run"], FALSE)      \* r3pro_trigger START
Halt(d)   == IF d.pcm = "run" THEN Queue(d, TRUE) ELSE d
StopP(d)  == [Halt(d) EXCEPT !.pcm = "setup", !.buf = <<>>]    \* K_PCM_DROP
CloseP(d) == [Halt(d) EXCEPT !.pcm = "none",  !.buf = <<>>]

Audible == D.pcm = "run" /\ D.on /\ D.buf # <<>> /\ Head(D.buf) = "M"
\* Music is heard and some channel holds a loud value that is not ours.
Loud == Audible /\ \E c \in Ch : ~D.own[c] /\ D.reg[c] < Q

\* r3pro_schedule_mute_work: starts late, writes two registers. Unmute writes the
\* loudest value (k07 section 5.2, inferred), mute writes 254, here Q.
JobBegin == /\ D.job # Off /\ D.run = Off
            /\ D' = [D EXCEPT !.run = D.job, !.job = Off, !.rs = "L",
                              !.rv = IF D.mute THEN Q ELSE 0, !.mute = FALSE]
            /\ UNCHANGED <<T, O, C, sig>>
JobWrite == /\ D.run # Off
            /\ D' = [D EXCEPT !.reg[D.rs] = D.rv, !.own[D.rs] = FALSE,
                              !.rs = IF D.rs = "L" THEN "R" ELSE "L",
                              !.run = IF D.rs = "L" THEN D.run ELSE Off,
                              !.rv = IF D.rs = "L" THEN @ ELSE 0]
            /\ UNCHANGED <<T, O, C, sig>>
Job == JobBegin \/ JobWrite

\* The DAC takes one chunk. An empty buffer stops the stream (stop_threshold).
Play == /\ D.pcm = "run" /\ D.buf # <<>> /\ (Prompt => C.pl = ChunkT)
        /\ D' = IF Len(D.buf) = 1 THEN [Halt(D) EXCEPT !.buf = <<>>, !.pcm = "xrun"]
                 ELSE [D EXCEPT !.buf = Tail(@)]
        /\ C' = [C EXCEPT !.pl = 0]
        /\ UNCHANGED <<T, O, sig>>

-----------------------------------------------------------------------------
(* Time. Counters stop at their limit, so the state space is finite. *)

WantIo(t)  == T[t].pc = "b3" \/ (T[t].pc = "aWait" /\ O.wake)
WantMix(t) == T[t].pc \in {"xLock", "xQ", "arm0", "set0", "ramp1", "b1",
                           "r1", "r6", "v1", "v3"}
\* A thread that cannot go on before something else happens.
Waits(t) == \/ T[t].pc = "idle" /\ (t = Aud => O.st # "RUNNING" \/ O.io # No)
            \/ T[t].pc \in {"slp", "full"} /\ ~T[t].slept
            \/ T[t].pc = "aWait" /\ ~O.wake
            \/ WantIo(t) /\ O.io # No
            \/ WantMix(t) /\ O.mix # No

Tick ==
  /\ Alive
  /\ D.job # 0 /\ D.run # 0                  \* the job keeps its deadline
  /\ Prompt => D.run = Off /\ \A t \in Thr : Waits(t)  \* its two writes take < 1 ms
  /\ Prompt /\ D.pcm = "run" => C.pl < ChunkT
  /\ T' = [t \in Thr |-> IF T[t].pc \in {"slp", "full"}
                         THEN [T[t] EXCEPT !.slept = TRUE] ELSE T[t]]
  /\ C' = [C EXCEPT !.age = Min(@ + 1, Max(Settle, AgainFor)),
                    !.again = IF @ > 0 THEN @ - 1 ELSE @,
                    !.up = 1, !.pl = IF Prompt /\ D.pcm = "run" THEN @ + 1 ELSE 0,
                    !.credit = 1,
                    !.hot = IF Prompt /\ Loud THEN Min(@ + 1, HotMax + 1) ELSE 0]
  /\ D' = [D EXCEPT !.job = IF @ > 0 THEN @ - 1 ELSE @,
                    !.run = IF @ > 0 THEN @ - 1 ELSE @]
  /\ <<T', C', D'>> # <<T, C, D>>
  /\ UNCHANGED <<O, sig>>

-----------------------------------------------------------------------------
(* Pieces used by every thread *)

\* After these set_att calls the thread does nothing but unlock mix. The unlock
\* is put together with the second write: it only lets others go on.
ThenUnlock == IF "mix_held" \in Mut THEN {"xDrop"} ELSE {"b3", "xDrop"}
SetAtt(t, v, r) == [T EXCEPT ![t].pc = IF O.mxok THEN "wL" ELSE r,
                             ![t].val = v, ![t].ret = r, ![t].er = FALSE]

\* output.c:quiet, mix just taken: live = 0, cur = 255, set_att
Quiet(t, r) == /\ T' = SetAtt(t, Q, r)
               /\ O' = [O EXCEPT !.mix = IF O.mxok \/ r \notin ThenUnlock THEN t
                                         ELSE No,
                                 !.live = FALSE, !.cur = Q]

\* out_mixer.c:es_set_att, two ioctls, the second also after a failed first
WriteL(t) ==
  /\ T[t].pc = "wL"
  /\ \/ /\ D' = Write1(D, "L", T[t].val)
        /\ T' = [T EXCEPT ![t].pc = "wR"]
     \/ /\ Fail /\ D' = D
        /\ T' = [T EXCEPT ![t].pc = "wR", ![t].er = TRUE]
  \* Ghost for RateOK: how far the left register really went up, against a
  \* value of ours. Not counted once the crash handler has started.
  /\ C' = [C EXCEPT !.credit =
             IF D'.reg["L"] < D.reg["L"] /\ D.own["L"] /\ sig = "none"
             THEN Max(@ - (D.reg["L"] - D'.reg["L"]), -1) ELSE @]
  /\ UNCHANGED <<O, sig>>
WriteR(t) ==
  /\ T[t].pc = "wR"
  /\ \/ /\ D' = IF "left_only" \in Mut /\ T[t].val = Q THEN D
                ELSE Write1(D, "R", T[t].val)
        /\ T' = [T EXCEPT ![t].pc = T[t].ret]
     \/ /\ Fail /\ D' = D
        /\ T' = [T EXCEPT ![t].pc = T[t].ret, ![t].er = TRUE]
  /\ O' = IF T[t].ret \in ThenUnlock THEN [O EXCEPT !.mix = No] ELSE O
  /\ UNCHANGED <<C, sig>>

\* output.c:vol_step and toward. Quieter at once, louder one step a tick.
\* last_up is taken after the write. old_last_up: it was taken before it.
UpBefore(rises) == [C EXCEPT !.up = IF rises /\ Old("old_last_up") THEN 0 ELSE @]
UpAfter(rises)  == [C EXCEPT !.up = IF rises /\ ~Old("old_last_up") THEN 0 ELSE @]
MayUp == C.up = 1 \/ "no_rate_limit" \in Mut
Next1 == IF O.tgt >= O.cur THEN O.tgt
         ELSE IF MayUp THEN Max(O.tgt, O.cur - 1) ELSE O.cur
Rises == Next1 < O.cur

\* output.c:stop_stream, io held, T[t].er is qerr
Drop(t) ==
  /\ T[t].pc = "xDrop"
  /\ \/ /\ D' = IF O.active /\ D.pcm # "none" /\ "no_drop" \notin Mut THEN StopP(D) ELSE D
        /\ T' = [T EXCEPT ![t].pc = IF T[t].er THEN "xQ" ELSE "xE"]
     \/ /\ Fail /\ O.active                       \* out_alsa.c:al_drop -> shut
        /\ D' = CloseP(D)
        /\ T' = [T EXCEPT ![t].pc = IF T[t].er THEN "xQ" ELSE "xE",
                          ![t].fin = "FAULT"]
  /\ O' = [O EXCEPT !.active = FALSE]
  /\ UNCHANGED <<C, sig>>
\* the quiet volume failed: once more, and if that fails too, port off
DropQ(t) == /\ T[t].pc = "xQ" /\ O.mix = No
            /\ Quiet(t, "xQ2") /\ UNCHANGED <<D, C, sig>>
DropQ2(t) ==
  /\ T[t].pc = "xQ2"
  /\ \/ ~T[t].er /\ D' = D
     \/ T[t].er /\ D' = [D EXCEPT !.on = FALSE]
     \/ T[t].er /\ Fail /\ D' = D
  /\ T' = [T EXCEPT ![t].pc = "xE", ![t].fin = "FAULT", ![t].er = FALSE]
  /\ O' = [O EXCEPT !.mix = No]
  /\ UNCHANGED <<C, sig>>
DropEnd(t) ==
  /\ T[t].pc = "xE"
  /\ D' = IF T[t].fin = "FAULT" /\ O.sk THEN CloseP(D) ELSE D
  /\ O' = [O EXCEPT !.sk = @ /\ T[t].fin # "FAULT",
                    !.st = IF @ # "FAULT" THEN T[t].fin ELSE @]
  /\ T' = [T EXCEPT ![t].pc = T[t].cont]
  /\ UNCHANGED <<C, sig>>

Sleep(t) == /\ T[t].pc = "slp" /\ T[t].slept
            /\ T' = [T EXCEPT ![t].pc = T[t].to, ![t].slept = FALSE, ![t].to = ""]
            /\ UNCHANGED <<O, D, C, sig>>

-----------------------------------------------------------------------------
(* Audio thread *)

A == T[Aud]
Go(p) == T' = [T EXCEPT ![Aud].pc = p]

\* Where an error goes. e is "cancel", "io" (sink ran dry) or "err".
\* old_mixer_io: out_mixer.c:put returned CORE_ERR_IO, which out_write and arm
\* take for an underrun. Now it is CORE_ERR_NOENT, here "err".
AErr(e, why) ==
  LET e2 == IF why = "mix" THEN (IF Old("old_mixer_io") THEN "io" ELSE "err") ELSE e
      F(fin, cont) == T' = [T EXCEPT ![Aud].pc = "xLock", ![Aud].fin = fin,
                                     ![Aud].cont = cont, ![Aud].why = why]
  IN IF e2 = "cancel"
     THEN IF A.op = "start" THEN F("CLOSED", "yield") ELSE Go("yield")
     ELSE IF e2 = "io" /\ A.op = "finish" /\ why = "" THEN Go("f3")
     ELSE IF e2 = "io" /\ A.op # "finish" THEN F("CLOSED", "aRet")
     ELSE F("FAULT", "aRet")

\* output.c:out_start, out_write, out_finish: lock io, look at halt_pending
ACall(op) ==
  /\ A.pc = "idle" /\ O.io = No
  /\ op # "start" => O.st = "RUNNING" \/ O.hp > 0    \* else they return at once
  /\ O' = [O EXCEPT !.io = Aud]
  /\ LET F(r) == T' = [T EXCEPT ![Aud] = r @@ [A EXCEPT !.op = op]]
     IN IF O.hp > 0 /\ "no_halt_flag" \notin Mut THEN F([pc |-> "yield"])
        ELSE IF op = "start"
        THEN IF ~O.sk \/ O.st = "FAULT" THEN F([pc |-> "aRet"])
             ELSE IF O.st = "RUNNING"
             THEN \/ F([pc |-> "aRet"])                      \* same parameters
                  \/ F([pc |-> "xLock", fin |-> "CLOSED", cont |-> "start2"])
             ELSE F([pc |-> "arm0"])
        ELSE IF op = "write" THEN F([pc |-> "svc", to |-> "w1"])
        ELSE F([pc |-> "feed", k |-> "S", n |-> 2, to |-> "f3"])
  /\ UNCHANGED <<D, C, sig>>

AStart2 == /\ A.pc = "start2" /\ Go(IF O.st = "FAULT" THEN "aRet" ELSE "arm0")
           /\ UNCHANGED <<O, D, C, sig>>

ARet == /\ A.pc = "aRet" /\ T' = [T EXCEPT ![Aud] = T0]
        /\ O' = [O EXCEPT !.io = No] /\ UNCHANGED <<D, C, sig>>

\* output.c:yield_to_halt: pthread_cond_wait gives io back
AYield == /\ A.pc = "yield"
          /\ IF O.hp = 0 THEN Go("aRet") /\ O' = O
             ELSE Go("aWait") /\ O' = [O EXCEPT !.io = No, !.wake = FALSE]
          /\ UNCHANGED <<D, C, sig>>
AWoken == /\ A.pc = "aWait" /\ O.wake /\ O.io = No
          /\ Go("yield") /\ O' = [O EXCEPT !.io = Aud, !.wake = FALSE]
          /\ UNCHANGED <<D, C, sig>>

\* output.c:fail: quiet under mix, then stop_stream
AFail == /\ A.pc = "xLock" /\ O.mix = No /\ Quiet(Aud, "xDrop")
         /\ UNCHANGED <<D, C, sig>>

\* output.c:feed, one chunk. The look at halt_pending and the sink's write are two
\* steps: a stop may come between them, and one more chunk goes in after its 255.
AFeed == /\ A.pc = "feed"
         /\ IF O.hp > 0 /\ "no_halt_flag" \notin Mut THEN AErr("cancel", "") ELSE Go("put")
         /\ UNCHANGED <<O, D, C, sig>>
\* out_alsa.c:al_write. 0 back means no room.
APut ==
  /\ A.pc = "put"
  /\ LET last  == A.n = 1
         ok(d) == /\ D' = d
                  /\ T' = [T EXCEPT ![Aud].n = @ - 1,
                                    ![Aud].pc = IF last THEN A.to ELSE "feed",
                                    ![Aud].to = IF last THEN "" ELSE @,
                                    ![Aud].k = IF last THEN "" ELSE @]
         more  == [D EXCEPT !.buf = Append(@, A.k)]
     IN \/ CASE D.pcm = "run" /\ Len(D.buf) < BufMax -> ok(more)
             [] D.pcm = "run" /\ Len(D.buf) >= BufMax ->
                  T' = [T EXCEPT ![Aud].pc = "full"] /\ D' = D
             [] D.pcm = "prep" ->                 \* start_threshold: 2 periods
                  ok(IF Len(D.buf) = 1 THEN Start(more) ELSE more)
             [] D.pcm = "xrun" ->
                  IF "recover_in_place" \in Mut /\ A.op = "write"
                  THEN Go("feed") /\ D' = [D EXCEPT !.pcm = "prep"]
                  ELSE AErr("io", "") /\ D' = D
             [] OTHER -> AErr("err", "") /\ D' = D
        \/ Fail /\ AErr("err", "") /\ D' = D
  /\ UNCHANGED <<O, C, sig>>

\* No room for OUT_WAIT_MS: volume_service whenever the state is RUNNING.
\* old_finish_no_service: only out_write did.
AFull ==
  /\ A.pc = "full" /\ (Prompt => A.slept)
  /\ IF O.st = "RUNNING" /\ ~(A.op = "finish" /\ Old("old_finish_no_service"))
     THEN T' = [T EXCEPT ![Aud].pc = "svc", ![Aud].slept = FALSE,
                         ![Aud].cont = A.to, ![Aud].to = "feedback"]
     ELSE T' = [T EXCEPT ![Aud].pc = "feed", ![Aud].slept = FALSE]
  /\ UNCHANGED <<O, D, C, sig>>

\* output.c:arm. ARMING, then quiet under mix
Arm0 == /\ A.pc = "arm0" /\ O.mix = No
        /\ T' = SetAtt(Aud, Q, "arm1")
        /\ O' = [O EXCEPT !.mix = Aud, !.live = FALSE, !.cur = Q, !.st = "ARMING"]
        /\ UNCHANGED <<D, C, sig>>
Arm1 == /\ A.pc = "arm1"
        /\ IF A.er THEN T' = [T EXCEPT ![Aud].pc = "xLock", ![Aud].fin = "FAULT",
                                       ![Aud].cont = "aRet", ![Aud].why = "mix"]
           ELSE Go("conf")
        /\ O' = [O EXCEPT !.mix = No] /\ UNCHANGED <<D, C, sig>>
\* out_alsa.c:al_configure: open, hw_params, prepare
Conf == /\ A.pc = "conf"
        /\ \/ /\ D' = [CloseP(D) EXCEPT !.pcm = "prep"]
              /\ T' = [T EXCEPT ![Aud].pc = "feed", ![Aud].k = "S",
                                ![Aud].n = 2, ![Aud].to = "tstart"]
           \/ /\ Fail /\ D' = CloseP(D)
              /\ \E f \in {"CLOSED", "FAULT"} :          \* UNSUPP or the rest
                   T' = [T EXCEPT ![Aud].pc = "xLock", ![Aud].fin = f,
                                  ![Aud].cont = "aRet"]
           \/ D.pcm # "none" /\ D' = CloseP(D) /\ T' = T   \* other parameters: shut first
        /\ O' = [O EXCEPT !.active = TRUE, !.lr = FALSE]
        /\ UNCHANGED <<C, sig>>
TStart == /\ A.pc = "tstart"
          /\ C' = [C EXCEPT !.age = 0, !.again = Again]
          /\ O' = [O EXCEPT !.st = "SETTLING"]
          /\ Go(IF "no_settle" \in Mut THEN "ramp1" ELSE "set0")
          /\ UNCHANGED <<D, sig>>
\* The clock is read before the write, so the last 255 comes after settle_ms.
\* old_clock_last: it was read after the write. n = 1: not yet time.
Set0 == /\ A.pc = "set0" /\ O.mix = No
        /\ IF O.hp > 0 THEN AErr("cancel", "") /\ O' = O
           ELSE /\ O' = [O EXCEPT !.mix = Aud, !.live = FALSE, !.cur = Q]
                /\ T' = [SetAtt(Aud, Q, "set1") EXCEPT
                           ![Aud].n = IF C.age < Settle /\ ~Old("old_clock_last")
                                      THEN 1 ELSE 0]
        /\ C' = IF "clock_restart" \in Mut THEN [C EXCEPT !.age = 0] ELSE C
        /\ UNCHANGED <<D, sig>>
Set1 == /\ A.pc = "set1"
        /\ IF A.er THEN AErr("io", "mix") /\ O' = [O EXCEPT !.mix = No]
           ELSE IF C.age >= Settle /\ A.n = 0
           THEN \/ Go("ramp1") /\ O' = [O EXCEPT !.mix = No]
                \/ /\ Dsd /\ Go("aRet")          \* DSD: RUNNING, ramp comes later
                   /\ O' = [O EXCEPT !.mix = No, !.lr = TRUE, !.st = "RUNNING"]
           ELSE /\ T' = [T EXCEPT ![Aud].pc = "tick", ![Aud].cont = "set0", ![Aud].n = 0]
                /\ O' = [O EXCEPT !.mix = No]
        /\ UNCHANGED <<D, C, sig>>
\* output.c:tick. Keeps silence queued, then sleeps 10 ms. Here too a stop may come
\* after the look at halt_pending; feed looks once more when there is silence to add.
ATick == /\ A.pc = "tick"
         /\ IF O.hp > 0 THEN AErr("cancel", "") ELSE Go("tput")
         /\ UNCHANGED <<O, D, C, sig>>
ATput ==
  /\ A.pc = "tput"
  /\ LET sleep == T' = [T EXCEPT ![Aud].pc = "slp", ![Aud].to = A.cont,
                                 ![Aud].cont = ""]
     IN \/ O.hp > 0 /\ AErr("cancel", "") /\ D' = D
        \/ D.pcm = "run" /\ Len(D.buf) < BufMax
           /\ D' = [D EXCEPT !.buf = Append(@, IF "settle_music" \in Mut THEN "M" ELSE "S")]
           /\ sleep
        \/ D.pcm = "run" /\ Len(D.buf) >= 2 /\ D' = D /\ sleep
        \/ D.pcm = "xrun" /\ AErr("io", "") /\ D' = D
        \/ (Fail \/ D.pcm \notin {"run", "xrun"})
           /\ AErr("err", "") /\ D' = D
  /\ UNCHANGED <<O, C, sig>>
\* vol_step under mix, after a look at halt_pending
Ramp1 ==
  /\ A.pc = "ramp1" /\ O.mix = No
  /\ IF O.hp > 0 /\ "ramp_ignores_halt" \notin Mut
     THEN AErr("cancel", "") /\ UNCHANGED <<O, C>>
     ELSE IF Next1 # O.cur
     THEN /\ T' = SetAtt(Aud, Next1, "ramp2")
          /\ O' = [O EXCEPT !.mix = Aud]
          /\ C' = UpBefore(Rises)
     ELSE IF O.cur = O.tgt
     THEN Go("aRet") /\ O' = [O EXCEPT !.live = TRUE, !.st = "RUNNING"] /\ C' = C
     ELSE T' = [T EXCEPT ![Aud].pc = "tick", ![Aud].cont = "ramp1"]
          /\ UNCHANGED <<O, C>>
  /\ UNCHANGED <<D, sig>>
Ramp2 ==
  /\ A.pc = "ramp2"
  /\ C' = UpAfter(~A.er /\ A.val < O.cur)
  /\ IF A.er THEN AErr("io", "mix") /\ O' = [O EXCEPT !.mix = No]
     ELSE /\ O' = [O EXCEPT !.mix = No, !.cur = A.val, !.live = (A.val = O.tgt),
                            !.st = IF A.val = O.tgt THEN "RUNNING" ELSE @]
          /\ IF A.val = O.tgt THEN Go("aRet")
             ELSE T' = [T EXCEPT ![Aud].pc = "tick", ![Aud].cont = "ramp1"]
  /\ UNCHANGED <<D, sig>>

\* output.c:volume_service. Goes on to A.to.
\* w1: out_write feeds its music. feedback: feed tries again. f4: out_finish sleeps.
SvcDone ==
  LET a == [T0 EXCEPT !.op = A.op] IN
  T' = [T EXCEPT ![Aud] =
          CASE A.to = "w1" -> [a EXCEPT !.pc = "feed", !.k = "M", !.n = 1, !.to = "aRet"]
            [] A.to = "feedback" -> [a EXCEPT !.pc = "feed", !.k = A.k, !.n = A.n, !.to = A.cont]
            [] A.to = "f4" -> [a EXCEPT !.pc = "slp", !.to = "f3"]]
Lead == D.pcm = "run" /\ D.buf # <<>> /\ ~("M" \in {D.buf[i] : i \in 1..Len(D.buf)}
                                           /\ Head(D.buf) = "M")
Svc ==
  /\ A.pc = "svc"
  /\ LET due  == C.again = 0
         ramp == O.lr /\ ~Lead
     IN IF ~due /\ ~ramp THEN SvcDone /\ UNCHANGED <<O, C>>
        ELSE IF O.mix # No THEN                              \* trylock failed
             SvcDone /\ UNCHANGED <<O, C>>
        ELSE IF O.hp > 0 /\ "ramp_ignores_halt" \notin Mut
        THEN AErr("cancel", "") /\ UNCHANGED <<O, C>>
        ELSE /\ O' = [O EXCEPT !.mix = Aud]
             /\ IF due
                THEN /\ T' = SetAtt(Aud, O.cur, "svc2")
                     /\ C' = [C EXCEPT !.again = IF C.age < AgainFor THEN Again
                                         ELSE IF Old("old_repeat_stops") THEN Off
                                         ELSE AgainSlow]
                ELSE Go("svc2") /\ C' = C
  /\ UNCHANGED <<D, sig>>
\* A write failed: quiet under the same lock, then the error goes up.
SvcQuiet == T' = SetAtt(Aud, Q, "svc4") /\ O' = [O EXCEPT !.live = FALSE, !.cur = Q]
Svc4 == /\ A.pc = "svc4" /\ AErr("io", "mix") /\ O' = [O EXCEPT !.mix = No]
        /\ UNCHANGED <<D, C, sig>>
Svc2 ==
  /\ A.pc = "svc2"
  /\ IF A.er THEN SvcQuiet /\ C' = C
     ELSE IF O.lr /\ ~Lead /\ Next1 # O.cur
     THEN /\ T' = SetAtt(Aud, Next1, "svc3") /\ O' = O
          /\ C' = UpBefore(Rises)
     ELSE /\ SvcDone /\ C' = C
          /\ O' = IF O.lr /\ ~Lead /\ O.cur = O.tgt
                  THEN [O EXCEPT !.mix = No, !.live = TRUE, !.lr = FALSE]
                  ELSE [O EXCEPT !.mix = No]
  /\ UNCHANGED <<D, sig>>
Svc3 ==
  /\ A.pc = "svc3"
  /\ IF A.er THEN SvcQuiet
     ELSE /\ SvcDone
          /\ O' = [O EXCEPT !.mix = No, !.cur = A.val, !.live = (A.val = O.tgt),
                            !.lr = (A.val # O.tgt)]
  /\ C' = UpAfter(~A.er /\ A.val < O.cur)
  /\ UNCHANGED <<D, sig>>

\* output.c:out_finish, the loop until all music was heard
F3 ==
  /\ A.pc = "f3"
  /\ IF O.hp > 0 THEN Go("yield")
     ELSE IF D.pcm = "run" /\ "M" \in {D.buf[i] : i \in 1..Len(D.buf)}
     THEN T' = [T EXCEPT ![Aud].pc = "svc", ![Aud].to = "f4"]
     ELSE T' = [T EXCEPT ![Aud].pc = "xLock", ![Aud].fin = "CLOSED",
                         ![Aud].cont = "aRet"]
  /\ UNCHANGED <<O, D, C, sig>>

AudioStep == \/ AStart2 \/ ARet \/ AYield \/ AWoken \/ AFail \/ AFeed \/ APut \/ AFull
             \/ Arm0 \/ Arm1 \/ Conf \/ TStart \/ Set0 \/ Set1 \/ ATick \/ ATput
             \/ Ramp1 \/ Ramp2 \/ Svc \/ Svc2 \/ Svc3 \/ Svc4 \/ F3

-----------------------------------------------------------------------------
(* Control threads *)

\* The first step of begin_stop, halt_pending + 1, is part of the call.
CCall(t) ==
  /\ T[t].pc = "idle"
  /\ \/ /\ t \in Halters
        /\ T' = [T EXCEPT ![t] = [T0 EXCEPT !.pc = "b1", !.op = "halt",
                                   !.fin = "CLOSED", !.cont = "hEnd"]]
        /\ O' = [O EXCEPT !.hp = @ + 1]
     \/ /\ t \in Routers
        /\ \E on \in BOOLEAN :
             T' = [T EXCEPT ![t] = [T0 EXCEPT !.pc = "b1", !.op = "route", !.on = on,
                                      !.fin = "CLOSED", !.cont = "r0"]]
        /\ O' = [O EXCEPT !.hp = @ + 1]
     \/ /\ t \in Setters /\ O' = O
        /\ T' = [T EXCEPT ![t].pc = "v1", ![t].op = "vol"]
  /\ UNCHANGED <<D, C, sig>>

\* output.c:begin_stop: halt_pending up, quiet under mix, then io
B0(t) == /\ T[t].pc = "b0" /\ T' = [T EXCEPT ![t].pc = "b1"]
         /\ O' = [O EXCEPT !.hp = @ + 1] /\ UNCHANGED <<D, C, sig>>
B1(t) == /\ T[t].pc = "b1" /\ O.mix = No /\ Quiet(t, "b3")
         /\ UNCHANGED <<D, C, sig>>
B3(t) == /\ T[t].pc = "b3" /\ O.io = No /\ T' = [T EXCEPT ![t].pc = "xDrop"]
         /\ O' = [O EXCEPT !.io = t, !.mix = IF "mix_held" \in Mut THEN No ELSE @] /\ UNCHANGED <<D, C, sig>>

\* output.c:end_stop: last one wakes the audio thread, then io is free
EndStop(t, o) ==
  /\ T' = [T EXCEPT ![t] = T0]
  /\ O' = [o EXCEPT !.hp = @ - 1, !.io = No,
                    !.wake = @ \/ (O.hp = 1 /\ T[Aud].pc = "aWait"
                                   /\ "no_broadcast" \notin Mut)]
HEnd(t) == T[t].pc = "hEnd" /\ EndStop(t, O) /\ UNCHANGED <<D, C, sig>>

\* output.c:out_route: close (io held, without mix), then quiet, switch, quiet, filter
R0(t) == /\ T[t].pc = "r0" /\ T' = [T EXCEPT ![t].pc = "r1"]
         /\ O' = [O EXCEPT !.sk = FALSE]
         /\ D' = IF O.sk THEN CloseP(D) ELSE D
         /\ UNCHANGED <<C, sig>>
R1(t) == /\ T[t].pc = "r1" /\ O.mix = No
         /\ T' = SetAtt(t, Q, "r2")
         /\ O' = [O EXCEPT !.mix = t, !.live = FALSE, !.cur = Q]
         /\ UNCHANGED <<D, C, sig>>
R2(t) ==
  /\ T[t].pc = "r2"
  /\ LET after == IF "no_quiet_after_switch" \in Mut THEN [T EXCEPT ![t].pc = "r4"]
                  ELSE SetAtt(t, Q, "r4")
     IN IF T[t].er \/ ~O.mxok
        THEN D' = D /\ T' = [T EXCEPT ![t].pc = "r6", ![t].k = "bad"]
        ELSE \/ D' = [Reset(D) EXCEPT !.on = T[t].on] /\ T' = after
             \/ D' = [D EXCEPT !.on = T[t].on] /\ T' = after    \* the same port again, or off: no reload
             \/ /\ Fail /\ D' \in {D, Reset(D)}
                /\ T' = [after EXCEPT ![t].k = "bad"]
  /\ O' = IF T'[t].pc = "r6" THEN [O EXCEPT !.mix = No] ELSE O
  /\ UNCHANGED <<C, sig>>
\* set_filter, still under mix; then open_sink (only memory, out_alsa.c:al_open)
R4(t) ==
  /\ T[t].pc = "r4"
  /\ \/ /\ ~T[t].er /\ T[t].k # "bad"
        /\ T' = [T EXCEPT ![t].pc = "r6"]
        /\ O' = [O EXCEPT !.mix = No, !.sk = T[t].on]
     \/ /\ (T[t].er \/ T[t].k = "bad" \/ Fail)
        /\ T' = [T EXCEPT ![t].pc = "r6", ![t].k = "bad"]
        /\ O' = [O EXCEPT !.mix = No]
  /\ UNCHANGED <<D, C, sig>>
\* second mix section: on an error quiet again and port off; retarget
R6(t) ==
  /\ T[t].pc = "r6" /\ O.mix = No
  /\ IF T[t].k = "bad"
     THEN Quiet(t, "r7")
     ELSE T' = [T EXCEPT ![t].pc = "r8"] /\ O' = O
  /\ UNCHANGED <<D, C, sig>>
R7(t) ==
  /\ T[t].pc = "r7"
  /\ D' \in {[D EXCEPT !.on = FALSE]} \cup (IF Fail THEN {D} ELSE {})
  /\ T' = [T EXCEPT ![t].pc = "r8"] /\ O' = [O EXCEPT !.mix = No]
  /\ UNCHANGED <<C, sig>>
R8(t) ==
  /\ T[t].pc = "r8"
  /\ EndStop(t, [O EXCEPT !.st = IF T[t].k = "bad" THEN "FAULT" ELSE "CLOSED"])
  /\ UNCHANGED <<D, C, sig>>

\* output.c:out_set_volume. VStep is the body of its loop, mix held.
VStep(t, tgt) ==
  LET n1 == IF tgt >= O.cur THEN (IF "down_waits" \in Mut THEN O.cur ELSE tgt)
            ELSE IF MayUp THEN Max(tgt, O.cur - 1) ELSE O.cur
  IN IF ~O.live /\ "setter_ignores_live" \notin Mut
     THEN /\ T' = [T EXCEPT ![t] = T0]
          /\ O' = [O EXCEPT !.tgt = tgt] /\ C' = C
     ELSE IF n1 # O.cur
     THEN /\ T' = [T EXCEPT ![t].pc = IF O.mxok THEN "wL" ELSE "v2",
                             ![t].val = n1, ![t].ret = "v2", ![t].er = FALSE]
          /\ O' = [O EXCEPT !.tgt = tgt, !.mix = t]
          /\ C' = UpBefore(n1 < O.cur)
     ELSE IF O.cur = tgt
     THEN T' = [T EXCEPT ![t] = T0] /\ O' = [O EXCEPT !.tgt = tgt] /\ C' = C
     ELSE /\ T' = [T EXCEPT ![t].pc = "slp", ![t].to = "v3"]
          /\ O' = [O EXCEPT !.tgt = tgt] /\ C' = C
V1(t) == /\ T[t].pc = "v1" /\ O.mix = No
         /\ \E g \in Tgts : VStep(t, g)
         /\ UNCHANGED <<D, sig>>
V2(t) ==
  /\ T[t].pc = "v2"
  /\ IF T[t].er                                  \* halt(o, OUT_FAULT)
     THEN LET h == [T0 EXCEPT !.pc = "b0", !.op = "halt", !.fin = "FAULT",
                              !.cont = "hEnd"]
          IN IF Old("old_setter_gap")
             THEN O' = [O EXCEPT !.mix = No] /\ T' = [T EXCEPT ![t] = h]
             ELSE /\ O' = [O EXCEPT !.live = FALSE, !.cur = Q]  \* quiet, same lock
                  /\ T' = [T EXCEPT ![t] = [h EXCEPT !.pc = "wL", !.val = Q,
                                                     !.ret = "v4"]]
     ELSE /\ O' = [O EXCEPT !.mix = No, !.cur = T[t].val]
          /\ T' = IF T[t].val = O.tgt THEN [T EXCEPT ![t] = T0]
                  ELSE [T EXCEPT ![t].pc = "slp", ![t].to = "v3"]
  /\ C' = UpAfter(~T[t].er /\ T[t].val < O.cur)
  /\ UNCHANGED <<D, sig>>
V4(t) == /\ T[t].pc = "v4" /\ O' = [O EXCEPT !.mix = No]
         /\ T' = [T EXCEPT ![t].pc = "b0", ![t].ret = "", ![t].er = FALSE]
         /\ UNCHANGED <<D, C, sig>>
V3(t) ==
  /\ T[t].pc = "v3" /\ O.mix = No
  /\ VStep(t, O.tgt)
  /\ UNCHANGED <<D, sig>>

CtlStep(t) == \/ B0(t) \/ B1(t) \/ B3(t) \/ HEnd(t) \/ R0(t) \/ R1(t) \/ R2(t)
              \/ R4(t) \/ R6(t) \/ R7(t) \/ R8(t) \/ V1(t) \/ V2(t) \/ V3(t)
              \/ V4(t)
Shared(t) == WriteL(t) \/ WriteR(t) \/ Drop(t) \/ DropQ(t) \/ DropQ2(t)
             \/ DropEnd(t) \/ Sleep(t)
Step(t) == Alive /\ (Shared(t) \/ IF t = Aud THEN AudioStep ELSE CtlStep(t))

-----------------------------------------------------------------------------
(* Death. output.c:on_signal runs beside the other threads, without locks:
   255 left, 255 right (out_mixer_emergency), DROP (out_alsa_emergency_drop),
   then raise. SIGKILL goes straight to "dead". Exit closes the stream.      *)
SigW(c, next) == /\ D' \in {Write1(D, c, Q)} \cup (IF Fail THEN {D} ELSE {})
                 /\ sig' = next
Signal ==
  /\ Crash
  /\ \/ sig = "none" /\ sig' = "s1" /\ D' = D
     \/ sig = "s1" /\ SigW("L", "s2")
     \/ sig = "s2" /\ SigW("R", "s3")
     \/ sig = "s3" /\ sig' = "s4"
        /\ D' = IF D.pcm \in {"none"} THEN D ELSE StopP(D)
     \/ sig \in {"none", "s4"} /\ sig' = "dead" /\ D' = CloseP(D)
  /\ UNCHANGED <<T, O, C>>
Dead == sig = "dead" /\ UNCHANGED vars

-----------------------------------------------------------------------------
\* out_new: quiet() is tried but its result is not looked at, and the former
\* program may have left any volume and a job behind. Without a router thread
\* the output starts routed, else nothing would ever play.
Init ==
  /\ T = [t \in Thr |-> T0]
  /\ sig = "none"
  /\ \E m \in (IF Routers = {} THEN {TRUE} ELSE BOOLEAN), g \in Tgts :
       O = [st |-> "CLOSED", active |-> FALSE, sk |-> Routers = {}, live |-> FALSE,
            cur |-> Q, tgt |-> g, lr |-> FALSE, hp |-> 0, io |-> No, mix |-> No,
            wake |-> FALSE, mxok |-> m]
  /\ \E j \in {Off, JobMax} :
       D = [reg |-> [c \in Ch |-> 0], own |-> [c \in Ch |-> FALSE],
            q |-> [c \in Ch |-> FALSE], pcm |-> "none", buf |-> <<>>,
            job |-> j, mute |-> FALSE, run |-> Off, rs |-> "L", rv |-> 0,
            on |-> TRUE, rst |-> {}]
  /\ C = [age |-> 0, again |-> Off, up |-> 1, credit |-> 1, hot |-> 0, pl |-> 0]

Next == \/ Alive /\ (\/ Job \/ Play
                     \/ \E op \in {"start", "write", "finish"} : ACall(op)
                     \/ \E t \in Ctl : CCall(t))
        \/ Tick \/ Signal \/ Dead \/ \E t \in Thr : Step(t)

(* Fairness. Threads get the CPU, time passes, the DAC plays, the kernel job
   runs. mix is held only for short steps, so a thread that wants it gets it
   in the end (strong). For io only weak fairness is assumed: a stop must win
   it through halt_pending, not through a fair mutex.                        *)
Fair == /\ WF_vars(Tick) /\ WF_vars(Alive /\ Play) /\ WF_vars(Alive /\ Job)
        /\ \A t \in Thr : WF_vars(Step(t)) /\ SF_vars(WantMix(t) /\ Step(t))
Spec     == Init /\ [][Next]_vars
LiveSpec == Spec /\ Fair

-----------------------------------------------------------------------------
(* Safety *)

TypeOK == /\ O.st \in {"CLOSED", "ARMING", "SETTLING", "RUNNING", "FAULT"}
          /\ O.hp \in 0..Cardinality(Ctl) /\ O.cur \in 0..Q
          /\ D.pcm \in {"none", "setup", "prep", "run", "xrun"}
          /\ Len(D.buf) <= BufMax

\* 1. No music is heard while a channel holds a loud value we did not write.
NoLoud == ~Loud

\* 2. The stream starts only after our last write to both channels was 255,
\*    and no port change came in between.
StartQuiet == [][D.pcm # "run" /\ D'.pcm = "run" => D.q["L"] /\ D.q["R"]]_vars

\* 3. Music enters the buffer only in RUNNING.
MusicRunning == [][Len(D'.buf) > Len(D.buf) /\ D'.buf[Len(D'.buf)] = "M"
                   => O.st = "RUNNING"]_vars

\* 4. Nobody inside (io free): CLOSED and FAULT have no running stream, and
\*    FAULT has none open at all.
StopsClosed == O.io = No /\ T[Aud].pc # "aWait" /\ Alive =>
                 /\ O.st \in {"CLOSED", "FAULT"} => D.pcm # "run" /\ ~O.active
                 /\ O.st = "FAULT" => D.pcm = "none" /\ ~O.sk
                 /\ O.st \in {"CLOSED", "FAULT", "RUNNING"}

\* 5. After a stop wrote 255, nobody of us writes a louder value before it ended.
HaltQuiet == \A t \in Ctl : T[t].pc \in {"b3", "xDrop"} /\ ~T[t].er =>
               \A c \in Ch : D.own[c] => D.reg[c] = Q

\* 6. At most one step up between two ticks (left register; the right one is
\*    written by the same call).
RateOK == C.credit >= 0

\* 7. After a port change nobody else gets the mixer before both channels were
\*    written again, unless the route failed: then no stream can start.
SwitchCovered == O.mix = No /\ D.rst # {} =>
                   ~O.sk /\ (O.st = "FAULT" \/ \E t \in Ctl : T[t].k = "bad")

\* 8. While live, the register is never left louder than the user asked for.
NotLouder == O.mix = No /\ O.live /\ sig = "none" /\ T[Aud].pc # "xLock"
             /\ (\A t \in Ctl : T[t].fin # "FAULT") => O.cur >= O.tgt

\* 9. A failed volume write ends in FAULT (CORE-SPEC section 9).
VolErrFault == T[Aud].pc = "aRet" /\ T[Aud].why = "mix" => O.st = "FAULT"

\* 10. No lock cycle between io and mix.
NoLockCycle == \A t, u \in Thr : ~(t # u /\ WantIo(t) /\ O.io = u
                                   /\ WantMix(u) /\ O.mix = t)

\* 11. With Prompt and a job later than Settle: a wrong volume is heard for at
\*     most HotMax ticks.
HotBound == C.hot <= HotMax

\* Not rules but checks of the model itself: TLC must be able to break them.
NeverMusic == ~Audible
NeverFault == O.st # "FAULT"

(* Liveness, for LiveSpec *)
HaltEnds   == \A t \in Ctl : T[t].pc = "b1" ~> (T[t].pc = "idle" \/ ~Alive)
NoLostWake == []<>~(Alive /\ T[Aud].pc = "aWait" /\ O.hp = 0)
StartEnds  == []<>(O.st \notin {"ARMING", "SETTLING"} \/ ~Alive)
=============================================================================
