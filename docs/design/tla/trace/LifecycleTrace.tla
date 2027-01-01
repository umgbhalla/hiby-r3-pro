-------------------------- MODULE LifecycleTrace --------------------------
(* Trace validation. Logs (module made by services_trace.c) holds runs of the real
   app/core/services code. Each entry says whose turn it was and what the state was after it.
   TLC looks for steps of Lifecycle.tla that explain every entry. Steps that the log cannot
   see one by one, such as the two halves of a look at the card, may happen in between.
   Accepted: for each run, the whole log can be explained. This tests the model against these
   runs of the C code. It proves nothing about other runs. *)
EXTENDS Lifecycle, TLC
L == INSTANCE Logs

VARIABLES run, at, hid          \* number of the run, entries explained, steps since then
tvars == <<vars, run, at, hid>>

SixTries == 6                   \* svc_usb.c:card_free
Names(q) == [i \in 1..Len(q) |-> IF q[i].k = "usb" THEN q[i].a ELSE q[i].k]
Same(e) ==
  /\ cardIn = e.cardIn /\ mnt = e.mnt /\ lun = e.lun /\ lost = e.lost /\ susp = e.susp /\ power = e.power
  /\ cards = e.cards /\ ejected = e.ejected /\ mounting = e.mounting /\ tries = e.tries
  /\ usbMode = e.usbMode /\ usbBusy = e.usbBusy /\ waiting = e.waiting /\ released = e.released
  /\ offMode = e.offMode /\ offArmed = e.offArmed
  /\ eng = e.eng /\ scan = e.scan /\ Held = e.lent /\ (want # 0) = e.want
  /\ Len(cmds) = e.ncmd /\ Names(jobs) = e.jobs /\ jrun = e.jrun /\ Names(pq) = e.pq
  /\ spc = "idle" /\ (e.rc # "-" => wpc = "done" /\ wrc = e.rc)

(* at least and at most how many steps, and which *)
Least(w) == IF w \in {"start", "services", "worker", "dispatch", "done"} THEN 0 ELSE 1
Most(w)  == CASE w = "services" -> 10 [] w \in {"start", "worker"} -> 3 [] w = "crash" -> 3 [] OTHER -> 1
Turn(w)  ==
  CASE w = "start" -> Svc
    [] w = "services" -> SvcCmd \/ LookA \/ LookB \/ Released \/ ReleaseTimeout \/ OffDue \/ OffWatchdog \/ UsbWatch
    [] w = "worker" -> Worker
    [] w = "dispatch" -> Dispatch
    [] w = "done" -> Done
    [] w = "player" -> Player \/ Play \/ StartScan \/ EndUse({"live", "stale"})
    [] w = "pull" -> Pull
    [] w = "insert" -> Insert
    [] w = "wake" -> Wake
    [] w = "hang" -> Hang
    [] w = "crash" -> IF hid = 0 THEN Crash ELSE LookA \/ LookB
    [] OTHER -> UserCmd /\ cmds' = Append(cmds, [k |-> w, n |-> 0])

TInit == Init /\ run \in 1..Len(L!Logs) /\ cardIn = L!Logs[run][1].cardIn /\ at = 0 /\ hid = 0
TNext ==
  /\ at < Len(L!Logs[run]) /\ run' = run
  /\ LET e == L!Logs[run][at + 1] IN
     \/ hid < Most(e.who) /\ Turn(e.who) /\ vars # vars' /\ hid' = hid + 1 /\ at' = at
     \/ hid >= Least(e.who) /\ Same(e) /\ UNCHANGED vars /\ hid' = 0 /\ at' = at + 1
TSpec == TInit /\ [][TNext]_tvars

(* one counter for each run: how far it was explained. Needs -workers 1 *)
ASSUME \A r \in 1..Len(L!Logs) : TLCSet(r, 0)
Note == TLCGet(run) >= at \/ TLCSet(run, at)
Accepted ==
  /\ \A r \in 1..Len(L!Logs) : \/ TLCGet(r) = Len(L!Logs[r])
                               \/ PrintT(<<"NOT EXPLAINED, run", r, "entry", TLCGet(r) + 1, L!Logs[r][TLCGet(r) + 1]>>)
  /\ \A r \in 1..Len(L!Logs) : TLCGet(r) = Len(L!Logs[r])
=============================================================================
