---------------------------- MODULE OutputTrace ----------------------------
(* Is a recorded run of the real app/core/output a behaviour of Output.tla?

   Log comes from output_trace.c. A step of the model that touches the kernel
   must be the next entry of the log: same thread, same value, same result. All
   other steps are hidden and TLC looks for a place for them. The model's clock
   may be one tick (10 ms) off the recorded one, never more.

   i is the next entry. The run is explained when i gets past the end.        *)
EXTENDS Output, OutputTraceData

VARIABLES i, call, bad, now
tvars == <<vars, i, call, bad, now>>

TQ == 32                           \* 255 and 32 steps of 8 below it
More == i <= Len(Log)
E == Log[i]
InTime == now >= E.t - 1 /\ now <= E.t + 1
Ev(k, t) == /\ More /\ E.k = k /\ E.w = t /\ InTime
            /\ i' = i + 1
            /\ E.l # -1 => D'.reg["L"] = E.l /\ D'.reg["R"] = E.r
Hidden == i' = i

Num == [s \in {ToString(n) : n \in 0..TQ} |-> CHOOSE n \in 0..TQ : ToString(n) = s]
VolOf == [s \in {"v" \o ToString(n) : n \in 0..TQ} |-> CHOOSE n \in 0..TQ : "v" \o ToString(n) = s]
IsVol(op) == op \in DOMAIN VolOf

(* What the step of thread t that Step(t) just made must look like in the log *)
Shows(t) ==
  LET p == T[t].pc IN
  CASE p = "wL" -> /\ Ev("L", t) /\ Num[E.v] = T[t].val
                   /\ D' = IF E.ok THEN Write1(D, "L", T[t].val) ELSE D
    [] p = "wR" -> /\ Ev("R", t) /\ Num[E.v] = T[t].val
                   /\ D' = IF E.ok THEN Write1(D, "R", T[t].val) ELSE D
    [] p = "xDrop" /\ O.active /\ D.pcm # "none" -> Ev(IF D'.pcm = "none" THEN "C" ELSE "D", t)
    [] p \in {"r0", "xE"} /\ D.pcm # "none" /\ D'.pcm = "none" -> Ev("C", t)
    [] p = "conf" /\ D'.pcm = "prep" -> Ev("O", t)
    [] p = "conf" /\ D.pcm # "none" -> Ev("C", t)
    [] p = "r2" /\ ~T[t].er /\ O.mxok -> Ev("P", t) /\ (E.ok <=> T'[t].k # "bad")
    [] p = "r7" \/ (p = "xQ2" /\ T[t].er) -> Ev("P", t) /\ D' = IF E.ok THEN [D EXCEPT !.on = FALSE] ELSE D
    [] p \in {"put", "tput"} /\ Len(D'.buf) > Len(D.buf) ->
         /\ Ev("W", t) /\ E.v = D'.buf[Len(D'.buf)]
         /\ E.start = (D.pcm = "prep" /\ D'.pcm = "run")
    [] p = "put" /\ T'[t].pc = "full" -> Ev("F", t)
    [] OTHER -> Hidden

(* The value the call will return: TRUE for an error *)
Result(t) ==
  LET p == T[t].pc  q == T'[t].pc IN
  bad' = [bad EXCEPT ![t] =
    IF t = Aud
    THEN \/ @
         \/ q = "yield"
         \/ (q = "xLock" /\ T'[t].cont = "aRet" /\ ~(T[t].op = "finish" /\ T'[t].fin = "CLOSED"))
         \/ (p = "start2" /\ q = "aRet")
         \/ (p = "xE" /\ T[t].op = "finish" /\ O'.st = "FAULT")
    ELSE IF p = "r8" THEN T[t].k = "bad"
    ELSE IF p = "hEnd" /\ call[t].op = "halt" THEN O.st = "FAULT"
    ELSE @ \/ (p = "v2" /\ T[t].er)]

TCall == /\ More /\ E.k = "call" /\ call[E.w].op = "" /\ InTime
         /\ i' = i + 1 /\ call' = [call EXCEPT ![E.w] = [op |-> E.v, in |-> FALSE]]
         /\ bad' = [bad EXCEPT ![E.w] = FALSE]
         /\ UNCHANGED <<vars, now>>
TRet == /\ More /\ E.k = "ret" /\ call[E.w].in /\ T[E.w].pc = "idle" /\ InTime
        /\ E.ok = ~bad[E.w]
        /\ i' = i + 1 /\ call' = [call EXCEPT ![E.w] = [op |-> "", in |-> FALSE]]
        /\ UNCHANGED <<vars, bad, now>>

Begun(t) == call' = [call EXCEPT ![t].in = TRUE] /\ UNCHANGED now /\ Hidden
TBeginA ==
  LET op == call[Aud].op IN
  /\ op # "" /\ ~call[Aud].in /\ Begun(Aud)
  /\ \/ ACall(op) /\ bad' = [bad EXCEPT ![Aud] = T'[Aud].pc = "yield" \/ (T'[Aud].pc = "aRet" /\ O.st # "RUNNING")]
     \/ /\ op # "start" /\ O.io = No /\ O.hp = 0 /\ O.st # "RUNNING"     \* refused at once
        /\ bad' = [bad EXCEPT ![Aud] = TRUE] /\ UNCHANGED vars
TBeginC(t) ==
  LET op == call[t].op IN
  /\ op # "" /\ ~call[t].in /\ Begun(t) /\ UNCHANGED bad
  /\ CCall(t)
  /\ T'[t].op = (IF IsVol(op) THEN "vol" ELSE IF op = "halt" THEN "halt" ELSE "route")
  /\ op \in {"route", "off"} => T'[t].on = (op = "route")

TStep(t) == /\ Step(t) /\ Shows(t) /\ Result(t)
            /\ T[t].pc = "v1" => O'.tgt = VolOf[call[t].op]
            /\ UNCHANGED <<call, now>>
TPlay == /\ Play /\ UNCHANGED <<call, bad, now>>
         /\ IF D'.pcm = "xrun" THEN More /\ Ev("X", E.w) ELSE Hidden
\* The mock runs the kernel's job in one go, and only when the log says so
TJob == /\ More /\ E.k = "J" /\ InTime /\ UNCHANGED <<call, bad, now>>
        /\ \/ JobBegin /\ D.mute = (E.v = "mute") /\ Hidden
           \/ JobWrite /\ (IF D.rs = "R" THEN Ev("J", E.w) ELSE Hidden)
TTick == /\ More /\ now <= E.t /\ now' = now + 1
         /\ \/ Tick
            \/ D.job # 0 /\ ~ENABLED Tick /\ UNCHANGED vars      \* nothing is waiting for time
         /\ UNCHANGED <<i, call, bad>>

TInit == /\ Init /\ O.mxok /\ O.tgt = TQ /\ D.job = Off
         /\ i = 1 /\ now = 0
         /\ call = [t \in Thr |-> [op |-> "", in |-> FALSE]]
         /\ bad = [t \in Thr |-> FALSE]
TNext == IF D.run # Off THEN TJob
         ELSE \/ TCall \/ TRet \/ TBeginA \/ TPlay \/ TJob \/ TTick
              \/ \E t \in Ctl : TBeginC(t)
              \/ \E t \in Thr : TStep(t)
TSpec == TInit /\ [][TNext]_tvars

Best == TLCSet(1, IF i > TLCGet(1) THEN i ELSE TLCGet(1))     \* how far any behaviour came
ASSUME TLCSet(1, 0)
Explained == /\ PrintT(<<"explained", TLCGet(1) - 1, "of", Len(Log)>>)
             /\ TLCGet(1) > Len(Log)
=============================================================================
