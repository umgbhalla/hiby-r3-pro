----------------------------- MODULE Lifecycle -----------------------------
(* The card, USB storage, suspend, power off and routes: app/core/services/ with
   player.c above it and the stock sys_server beside it.

   Fix : repairs. {} is the code of commit 6bb0f64. The working tree of 2027-01-02 02:25 has all
         of them except "trust"; Now lists them. Read again line by line for that version.
   Mut : mistakes put in on purpose, to see that TLC finds them.
   Feat: which parts take part, so that each run stays small.

   The actions Pl... follow engine/player.c. Fix "hold" is its flag "lent", "join" is the new
   ctl_let_go that waits for the scan and for the engine.

   Time is not counted: a timer may end at any moment after it was set. That allows
   more orders than the real clock does, never fewer. *)
EXTENDS Naturals, Sequences, FiniteSets

CONSTANTS Feat, Fix, Mut, MaxPull, MaxReq, MaxCrash, MaxJobs, MaxTry

VARIABLES
  (* hardware, kernel, sys_server *)
  cardIn,   \* the card is in the slot: /dev/mmcblk0p1 exists
  mnt,      \* /mnt/sd_0: "no", "live", "stale" (mounted, but that card is gone)
  lun,      \* f_mass_storage/lun/file: "empty", "live", "stale"
  mreq,     \* MOUNT requests that sys_server answered with OK but has not done yet
  lost,     \* a "remove" uevent that no look has used yet: svc_core.pulled
  hp,       \* the output in use (headphones or Bluetooth) is there
  susp,     \* the device sleeps
  power,    \* "on", "off"
  pulls, reqs, crashes,      \* budgets
  (* services thread: svc_core *)
  spc, rdm, seen,            \* inside card_look: what /proc/mounts said, the remove event used
  cmds, jobs, jrun,
  cards, ejected, mounting, tries,
  usbMode, usbBusy, waiting, released, relSeq,
  offMode, offArmed, sjack, idle,
  act,                       \* S->activity, atomic
  (* worker thread *)
  wpc, wrc, wtry,            \* wrc: "ok", "fail", "lent" (failed, card still lent)
  (* player.c *)
  pq,                        \* svc_event calls that player.c has not handled
  hold, want, stopReq,       \* hold: services own the audio device, see Held; want: ack owed
  eng, scan,                 \* card file held open: "none", "live", "stale"
  idleBad                    \* history: idle power off began during playback

env    == <<cardIn, mnt, lun, mreq, lost, hp, susp, power, pulls, reqs, crashes>>
svcCard== <<cards, ejected, mounting, tries>>
svcUsb == <<usbMode, usbBusy, waiting, released, relSeq>>
svcOff == <<offMode, offArmed, sjack, idle, act, idleBad>>
svcQ   == <<cmds, jobs, jrun>>
look   == <<spc, rdm, seen>>
wrk    == <<wpc, wrc, wtry>>
ply    == <<hold, want, stopReq, eng, scan>>
vars   == <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, pq, ply>>

Playing == eng # "none"
Run     == power = "on" /\ ~susp            \* threads run
SvcIdle == Run /\ spc = "idle"              \* services thread between two steps
NOTE    == [k |-> "note", n |-> 0]          \* SVC_EV_ERROR or SVC_EV_STATUS, no id
RESUMED == [k |-> "res", n |-> 0]
Now == {"mount", "seq", "resume", "drop", "watchdog", "remove", "cycle", "hold", "join"}
Say(q, e)  == IF e = NOTE /\ "resume" \in Fix THEN q ELSE Append(q, e)
(* svc_release_over: RESUMED only when somebody waited for the release. Without "cycle" the code
   had forgotten that by now, so the repair "resume" alone must always say it. *)
SayEnd(q)  == IF "resume" \notin Fix THEN Append(q, NOTE)
              ELSE IF "cycle" \in Fix /\ waiting = "no" THEN q ELSE Append(q, RESUMED)
Job(k, a, b) == [k |-> k, a |-> a, b |-> b]
Full    == Len(jobs) >= MaxJobs             \* svc_core.c:svc_job_add, SVC_JOBS

Init ==
  /\ cardIn \in BOOLEAN /\ mnt = "no" /\ lun = "empty" /\ mreq = 0 /\ lost = FALSE /\ hp = TRUE
  /\ susp = FALSE /\ power = "on" /\ pulls = 0 /\ reqs = 0 /\ crashes = 0
  /\ spc = "idle" /\ rdm = FALSE /\ seen = FALSE /\ cmds = <<>> /\ jobs = <<>> /\ jrun = FALSE
  /\ cards = FALSE /\ ejected = FALSE /\ mounting = FALSE /\ tries = 0
  /\ usbMode = "charge" /\ usbBusy = FALSE /\ waiting = "no" /\ released = FALSE /\ relSeq = 0
  /\ offMode = "no" /\ offArmed = FALSE /\ sjack = TRUE /\ idle = 0 /\ act = FALSE
  /\ wpc = "none" /\ wrc = "ok" /\ wtry = 0
  /\ pq = <<>> /\ hold = FALSE /\ want = 0 /\ stopReq = FALSE /\ eng = "none" /\ scan = "none"
  /\ idleBad = FALSE

-----------------------------------------------------------------------------
(* The world *)
Dead(x) == IF x = "live" THEN "stale" ELSE x

Pull ==
  /\ Run /\ cardIn /\ pulls < MaxPull
  /\ cardIn' = FALSE /\ pulls' = pulls + 1 /\ lost' = ("remove" \in Fix)
  /\ mnt' = Dead(mnt) /\ lun' = Dead(lun) /\ eng' = Dead(eng) /\ scan' = Dead(scan)
  /\ UNCHANGED <<mreq, hp, susp, power, reqs, crashes, svcCard, svcUsb, svcOff, svcQ, look,
                 wrk, pq, hold, want, stopReq>>

Insert ==
  /\ Run /\ ~cardIn /\ cardIn' = TRUE
  /\ UNCHANGED <<mnt, lun, mreq, lost, hp, susp, power, pulls, reqs, crashes, svcCard, svcUsb,
                 svcOff, svcQ, look, wrk, pq, ply>>

(* docs/re/p41-network.md 2.1: the handler answers "OK" after it has queued the request;
   a thread of sys_server runs "mount -t vfat,exfat" later. It knows nothing of lun/file. *)
SysMount ==
  /\ Run /\ mreq > 0 /\ mreq' = mreq - 1
  /\ mnt' \in IF cardIn /\ mnt = "no" THEN {"live", "no"} ELSE {mnt}
  /\ UNCHANGED <<cardIn, lun, lost, hp, susp, power, pulls, reqs, crashes, svcCard, svcUsb, svcOff,
                 svcQ, look, wrk, pq, ply>>

(* headphones out or Bluetooth lost, and back *)
Jack ==
  /\ "jack" \in Feat /\ Run /\ (hp => pulls < MaxPull)
  /\ hp' = ~hp /\ pulls' = IF hp THEN pulls + 1 ELSE pulls
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, lost, susp, power, reqs, crashes, svcCard, svcUsb, svcOff,
                 svcQ, look, wrk, pq, ply>>

(* the power key ends the sleep. Assumed to happen some day. *)
Wake ==
  /\ susp /\ power = "on" /\ susp' = FALSE /\ wpc' = "done" /\ wrc' = "ok"
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, lost, hp, power, pulls, reqs, crashes, svcCard, svcUsb, svcOff,
                 svcQ, look, wtry, pq, ply>>

(* The process dies anywhere; the wrapper starts it again. Kernel state stays, and so do the
   requests in sys_server. svc_usb.c:svc_usb_init reads lun/file to find out what was going on. *)
Crash ==
  /\ "crash" \in Feat /\ Run /\ crashes < MaxCrash /\ wpc # "hung"
  /\ crashes' = crashes + 1
  /\ spc' = "idle" /\ rdm' = FALSE /\ seen' = FALSE /\ cmds' = <<>> /\ jobs' = <<>> /\ jrun' = FALSE
  /\ cards' = FALSE /\ ejected' = FALSE /\ mounting' = FALSE /\ tries' = 0
  /\ usbMode' = IF lun # "empty" /\ "forgetlun" \notin Mut THEN "storage" ELSE "charge"
  /\ usbBusy' = FALSE /\ waiting' = "no" /\ released' = FALSE
  /\ offMode' = "no" /\ offArmed' = FALSE /\ sjack' = hp /\ idle' = 0 /\ act' = FALSE
  /\ wpc' = "none" /\ wrc' = "ok" /\ wtry' = 0
  /\ pq' = <<>> /\ hold' = FALSE /\ want' = 0 /\ stopReq' = FALSE /\ eng' = "none" /\ scan' = "none"
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, hp, susp, power, pulls, reqs, relSeq, idleBad>>
  /\ lost' = ("trust" \in Fix /\ mnt # "no")    \* PROPOSED: a mount found at start is not trusted

(* pl_usb_mode, pl_card_eject, pl_power_off ...: svc_core.c:svc_post, one lock section *)
UserCmds == (IF "usb" \in Feat THEN {"storage", "charge"} ELSE {}) \cup
            (Feat \cap {"eject", "suspend", "off", "recovery"})
UserCmd ==
  /\ Run /\ reqs < MaxReq
  /\ \E k \in UserCmds : cmds' = Append(cmds, [k |-> k, n |-> 0])
  /\ reqs' = reqs + 1
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, lost, hp, susp, power, pulls, crashes, svcCard, svcUsb, svcOff,
                 jobs, jrun, look, wrk, pq, ply>>

-----------------------------------------------------------------------------
(* Services thread. It never waits, so one action is one timer, command or done(). *)

(* svc_power.c:svc_want_release. Gives the new waiting, released, relSeq, pq. *)
AskRelease(who) ==
  /\ waiting' = who /\ released' = FALSE /\ relSeq' = relSeq + 1
  /\ pq' = Append(pq, [k |-> "rel", n |-> relSeq + 1])

(* svc_power.c:begin_off *)
BeginOff(mode, q) ==
  IF offMode # "no" THEN /\ UNCHANGED <<offMode, offArmed>> /\ pq' = q
  ELSE /\ offMode' = mode /\ offArmed' = TRUE /\ pq' = Append(q, [k |-> "off", n |-> 0])

(* svc_usb.c:usb_go *)
UsbGo(to) ==
  IF Full THEN /\ usbBusy' = FALSE /\ pq' = SayEnd(pq) /\ UNCHANGED jobs
  ELSE /\ usbBusy' = TRUE /\ jobs' = Append(jobs, Job("usb", to, usbMode)) /\ UNCHANGED pq

(* svc_core.c:svc_step -> run_cmd *)
SvcCmd ==
  /\ SvcIdle /\ cmds # <<>>
  /\ cmds' = Tail(cmds)
  /\ LET c == Head(cmds) IN
     IF offMode # "no" /\ c.k # "rel"
     THEN UNCHANGED <<svcCard, svcUsb, svcOff, jobs, pq>>
     ELSE CASE c.k = "rel" ->            \* svc_power.c:svc_power_cmd CMD_RELEASED
            /\ released' = IF "seq" \in Fix /\ c.n # relSeq THEN released ELSE TRUE
            /\ UNCHANGED <<usbMode, usbBusy, waiting, relSeq, svcCard, svcOff, jobs, pq>>
          [] c.k \in {"storage", "charge"} ->  \* svc_usb.c:usb_switch
            IF usbBusy THEN /\ pq' = Say(pq, NOTE) /\ UNCHANGED <<svcCard, svcUsb, svcOff, jobs>>
            ELSE IF c.k = usbMode THEN UNCHANGED <<svcCard, svcUsb, svcOff, jobs, pq>>
            ELSE IF c.k = "charge"
            THEN /\ UsbGo("charge") /\ UNCHANGED <<usbMode, waiting, released, relSeq, svcCard, svcOff>>
            ELSE IF waiting # "no"
            THEN /\ pq' = Say(pq, NOTE) /\ UNCHANGED <<svcCard, svcUsb, svcOff, jobs>>
            ELSE /\ usbBusy' = TRUE /\ AskRelease("usb")
                 /\ UNCHANGED <<usbMode, svcCard, svcOff, jobs>>
          [] c.k = "eject" ->            \* svc_card.c:svc_card_cmd
            IF ~cards \/ usbBusy \/ Full
            THEN /\ pq' = Say(pq, NOTE) /\ UNCHANGED <<svcCard, svcUsb, svcOff, jobs>>
            ELSE /\ ejected' = TRUE /\ jobs' = Append(jobs, Job("eject", "", ""))
                 /\ UNCHANGED <<cards, mounting, tries, svcUsb, svcOff, pq>>
          [] c.k = "suspend" ->          \* svc_power.c:svc_power_cmd CMD_SUSPEND
            IF usbMode # "charge" \/ usbBusy \/ waiting # "no"
            THEN /\ pq' = Say(pq, NOTE) /\ UNCHANGED <<svcCard, svcUsb, svcOff, jobs>>
            ELSE /\ AskRelease("suspend") /\ UNCHANGED <<usbMode, usbBusy, svcCard, svcOff, jobs>>
          [] OTHER ->                    \* CMD_OFF; update_work and its checks are left out
            /\ BeginOff(c.k, pq)
            /\ UNCHANGED <<sjack, idle, act, idleBad, svcCard, svcUsb, jobs>>
  /\ UNCHANGED <<env, jrun, look, wrk, ply>>

(* svc_card.c:card_look is two reads: /proc/mounts, then access() on the device. Looks that
   could change nothing are left out. uevents, the 30 s poll and results all lead here.
   While a mount or a clean-up runs (mounting) a look does nothing.
   "remove" \in Fix: a remove event counts as "not there" even when the node is back. *)
LookA ==
  /\ SvcIdle /\ offMode = "no" /\ ~mounting /\ ~(lost /\ mnt # "no" /\ Full)
  /\ \/ cards # (mnt # "no" /\ cardIn) \/ lost
     \/ ~cardIn /\ (ejected \/ tries # 0 \/ (mnt # "no" /\ ~Full))
     \/ /\ cardIn /\ mnt = "no" /\ ~ejected /\ ~mounting /\ usbMode # "storage" /\ ~usbBusy
        /\ tries <= MaxTry /\ ~Full
  /\ spc' = "look" /\ rdm' = (mnt # "no") /\ seen' = lost /\ lost' = FALSE
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, hp, susp, power, pulls, reqs, crashes, svcCard, svcUsb, svcOff, svcQ, wrk, pq, ply>>

LookB ==
  /\ Run /\ spc = "look" /\ spc' = "idle" /\ rdm' = FALSE /\ seen' = FALSE
  /\ IF ~cardIn \/ seen
     THEN /\ ejected' = FALSE /\ tries' = 0 /\ cards' = FALSE /\ UNCHANGED pq
          /\ mounting' = (rdm /\ ~Full)
          /\ jobs' = IF rdm /\ ~Full THEN Append(jobs, Job("gone", "", "")) ELSE jobs
     ELSE IF rdm
     THEN /\ tries' = 0 /\ cards' = TRUE /\ UNCHANGED <<ejected, mounting, jobs, pq>>
     ELSE /\ cards' = FALSE /\ UNCHANGED ejected
          /\ IF ~ejected /\ ~mounting /\ (usbMode # "storage" \/ "mountinstorage" \in Mut) /\ ~usbBusy
             THEN IF tries < MaxTry
                  THEN /\ tries' = tries + 1 /\ mounting' = ~Full /\ UNCHANGED pq
                       /\ jobs' = IF Full THEN jobs ELSE Append(jobs, Job("mount", "", ""))
                  ELSE /\ tries' = MaxTry + 1 /\ UNCHANGED <<mounting, jobs>>
                       /\ pq' = IF tries = MaxTry THEN Say(pq, NOTE) ELSE pq
             ELSE UNCHANGED <<tries, mounting, jobs, pq>>
  /\ UNCHANGED <<env, svcUsb, svcOff, cmds, jrun, wrk, ply>>

(* svc_usb.c:svc_usb_tick: no computer, or it left *)
UsbWatch ==
  /\ SvcIdle /\ offMode = "no" /\ usbMode = "storage" /\ ~usbBusy
  /\ pq = <<>>                \* WATCH_MS is 20 s: player.c has read its events by then
  /\ UsbGo("charge")
  /\ UNCHANGED <<env, svcCard, usbMode, waiting, released, relSeq, svcOff, cmds, jrun, look, wrk, ply>>

(* svc_power.c:svc_power_tick, S->waiting *)
Released ==
  /\ SvcIdle /\ offMode = "no" /\ waiting \in {"usb", "suspend"} /\ released
  /\ waiting' = IF "cycle" \in Fix /\ ~Full THEN "job" ELSE "no"   \* "job": wait_until = 0, until done()
  /\ IF waiting = "usb" THEN UsbGo("storage")
     ELSE /\ UNCHANGED usbBusy
          /\ IF Full THEN /\ pq' = Append(pq, RESUMED) /\ UNCHANGED jobs
             ELSE /\ jobs' = Append(jobs, Job("suspend", "", "")) /\ UNCHANGED pq
  /\ UNCHANGED <<env, svcCard, usbMode, released, relSeq, svcOff, cmds, jrun, look, wrk, ply>>

(* 5 s without an answer *)
ReleaseTimeout ==
  /\ SvcIdle /\ offMode = "no" /\ waiting \in {"usb", "suspend"} /\ ~released
  /\ waiting' = "no"
  /\ IF waiting = "usb" THEN /\ usbBusy' = FALSE /\ pq' = SayEnd(pq)
     ELSE /\ UNCHANGED usbBusy /\ pq' = Append(Say(pq, NOTE), RESUMED)
  /\ UNCHANGED <<env, svcCard, usbMode, released, relSeq, svcOff, svcQ, look, wrk, ply>>

(* svc_power.c:svc_power_tick, S->off_at: what has not started will not start *)
OffDue ==
  /\ SvcIdle /\ offMode # "no" /\ offArmed
  /\ offArmed' = FALSE
  /\ jobs' = Append(IF jrun THEN <<Head(jobs)>> ELSE <<>>, Job("off", offMode, ""))
  /\ IF "drop" \in Fix
     THEN LET gone == {jobs[i].k : i \in (IF jrun THEN 2 ELSE 1)..Len(jobs)} IN
          (* each dropped job gets its done() with CORE_ERR_CANCEL; a request still waiting for its
             answer goes on by itself should the updater fail to start *)
          /\ usbBusy' = IF "usb" \in gone THEN FALSE ELSE usbBusy
          /\ mounting' = IF gone \cap {"mount", "gone"} # {} THEN FALSE ELSE mounting
          /\ ejected' = IF "eject" \in gone \/ ("usb" \in gone /\ usbMode # "storage") THEN FALSE ELSE ejected
          /\ tries' = IF "usb" \in gone /\ usbMode # "storage" THEN 0 ELSE tries
          /\ IF waiting = "job" /\ gone \cap {"usb", "suspend"} # {}
             THEN waiting' = "no" /\ pq' = Append(pq, RESUMED) ELSE UNCHANGED <<waiting, pq>>
     ELSE UNCHANGED <<usbBusy, mounting, ejected, tries, waiting, pq>>
  /\ UNCHANGED <<env, cards, usbMode, released, relSeq, offMode, sjack, idle, act,
                 idleBad, cmds, jrun, look, wrk, ply>>

(* svc_power.c:svc_power_tick, off_last: 40 s later the services thread ends a power off that the
   worker has not finished. It goes by the clock and does not know whether the worker hangs or
   is only slow. Spec demands this step only when it hangs, or it would hide a worker that
   forgets to power off. *)
OffWatchdog ==
  /\ "watchdog" \in Fix /\ SvcIdle /\ offMode # "no" /\ ~offArmed
  /\ power' = "off"
  /\ UNCHANGED <<cardIn, mnt, lun, mreq, lost, hp, susp, pulls, reqs, crashes, svcCard, svcUsb, svcOff,
                 svcQ, look, wrk, pq, ply>>

(* svc_power.c:svc_power_tick, idle_from. player.c must call svc_activity while it plays at
   least once per period: that is the guard. *)
IdleTick ==
  /\ "idle" \in Feat /\ SvcIdle /\ offMode = "no"
  /\ (Playing /\ "noactivity" \notin Mut) => act
  /\ act' = FALSE
  /\ IF act \/ usbMode # "charge" THEN /\ idle' = 0 /\ UNCHANGED <<offMode, offArmed, pq, idleBad>>
     ELSE IF idle = 0 THEN /\ idle' = 1 /\ UNCHANGED <<offMode, offArmed, pq, idleBad>>
     ELSE /\ idle' = 1 /\ BeginOff("off", pq) /\ idleBad' = (idleBad \/ Playing)
  /\ UNCHANGED <<env, svcCard, svcUsb, sjack, svcQ, look, wrk, ply>>

(* svc_core.c:svc_on_uevent "switch" -> svc_card.c:svc_jack_set; svc_jack_read when one was lost *)
SvcJack ==
  /\ SvcIdle /\ sjack # hp
  /\ sjack' = hp /\ pq' = Append(pq, [k |-> "jack", n |-> IF hp THEN 1 ELSE 0])
  /\ UNCHANGED <<env, svcCard, svcUsb, offMode, offArmed, idle, act, idleBad, svcQ, look, wrk, ply>>

Start(j) ==
  CASE j.k = "usb" -> IF j.b = "storage" THEN "u_close" ELSE IF j.a = "storage" THEN "u_dev" ELSE "u_set"
    [] OTHER -> j.k

(* svc_loop.c:services_main -> svc_job_next, to_worker *)
Dispatch ==
  /\ SvcIdle /\ jobs # <<>> /\ ~jrun
  /\ jrun' = TRUE /\ wpc' = Start(Head(jobs)) /\ wrc' = "ok" /\ wtry' = 0
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, cmds, jobs, look, pq, ply>>

(* svc_loop.c:services_main -> svc_core.c:svc_job_finish -> done() *)
Done ==
  /\ SvcIdle /\ jrun /\ wpc = "done"
  /\ jrun' = FALSE /\ jobs' = Tail(jobs) /\ wpc' = "none" /\ wrc' = "ok"
  /\ LET j == Head(jobs) IN
     CASE j.k \in {"mount", "gone"} -> /\ mounting' = FALSE          \* mount_done, gone_done
                           /\ UNCHANGED <<cards, ejected, tries, svcUsb, svcOff, pq>>
       [] j.k = "eject" -> /\ ejected' = IF wrc = "ok" THEN ejected ELSE FALSE   \* eject_done
                           /\ pq' = IF wrc = "ok" THEN pq ELSE Say(pq, NOTE)
                           /\ UNCHANGED <<cards, mounting, tries, svcUsb, svcOff>>
       [] j.k = "usb" ->                                              \* usb_done
            LET m == IF wrc = "ok" THEN j.a ELSE IF wrc = "lent" THEN "storage" ELSE "charge" IN
            /\ usbBusy' = FALSE /\ usbMode' = m /\ pq' = SayEnd(pq)
            /\ waiting' = IF waiting = "job" THEN "no" ELSE waiting
            /\ tries' = IF m # "storage" THEN 0 ELSE tries
            /\ ejected' = IF m # "storage" THEN FALSE ELSE ejected
            /\ UNCHANGED <<cards, mounting, released, relSeq, svcOff>>
       [] j.k = "suspend" -> /\ pq' = Append(pq, RESUMED)             \* suspend_done
                             /\ waiting' = IF waiting = "job" THEN "no" ELSE waiting
                             /\ UNCHANGED <<svcCard, usbMode, usbBusy, released, relSeq, svcOff>>
       [] j.k = "off" -> /\ offMode' = "no" /\ pq' = Say(pq, NOTE)    \* off_done, only after a failure
                         /\ UNCHANGED <<offArmed, sjack, idle, act, idleBad, svcCard, svcUsb>>
  /\ UNCHANGED <<env, cmds, look, wtry, ply>>

-----------------------------------------------------------------------------
(* Worker thread: svc_loop.c:worker_main runs work(). One action per blocking call. *)
Files == (eng # "none" /\ eng = mnt) \/ (scan # "none" /\ scan = mnt)  \* umount2(0) gives EBUSY

WGo(pc, rc) == wpc' = pc /\ wrc' = rc
WSame == <<svcCard, svcUsb, svcOff, svcQ, look, pq, ply, cardIn, lost, hp, pulls, reqs, crashes>>

WMount ==                                     \* svc_card.c:mount_work
  /\ wpc = "mount" /\ UNCHANGED <<lun, susp, power, wtry>>
  /\ IF "mount" \in Fix                       \* mount(2) by ourselves, no queue
     THEN /\ UNCHANGED mreq
          /\ \/ (lun = "empty" \/ "nolunguard" \in Mut) /\ cardIn /\ mnt = "no" /\ mnt' = "live" /\ WGo("done", "ok")
             \/ mnt' = mnt /\ WGo("done", "fail")
     ELSE /\ UNCHANGED mnt
          /\ \/ mreq < 2 /\ mreq' = mreq + 1 /\ wpc' = "done" /\ wrc' \in {"ok", "fail"}  \* fail: answer came late
             \/ mreq' = mreq /\ WGo("done", "fail")
WGone ==                                      \* svc_card.c:gone_work, MNT_DETACH
  /\ wpc = "gone" /\ mnt' = "no" /\ WGo("done", "ok") /\ UNCHANGED <<lun, mreq, susp, power, wtry>>
WEject ==                                     \* svc_card.c:eject_work, sync + umount2(0)
  /\ wpc = "eject" /\ UNCHANGED <<lun, mreq, susp, power, wtry>>
  /\ IF Files THEN UNCHANGED mnt /\ WGo("done", "fail") ELSE mnt' = "no" /\ WGo("done", "ok")
(* svc_usb.c:usb_work *)
WClose ==                                     \* lun_close: the driver may refuse
  /\ wpc = "u_close" /\ UNCHANGED <<mnt, mreq, susp, power, wtry>>
  /\ \/ lun' = "empty" /\ WGo("u_set", "ok")
     \/ lun # "empty" /\ UNCHANGED lun /\ WGo("done", "lent")
WDev ==
  /\ wpc = "u_dev" /\ UNCHANGED <<mnt, lun, mreq, susp, power, wtry>>
  /\ IF cardIn THEN WGo("u_mnt", "ok") ELSE WGo("u_back", "fail")
WMnt ==                                       \* card_free: read /proc/mounts
  /\ wpc = "u_mnt" /\ UNCHANGED <<mnt, lun, mreq, susp, power, wtry>>
  /\ IF mnt = "no" THEN WGo("u_lun", "ok") ELSE WGo("u_umount", "ok")
UmTries == MaxTry                             \* 6 in the code; trace/ sets that
WUmount ==                                    \* card_free: sync + umount2(0), a few tries
  /\ wpc = "u_umount" /\ UNCHANGED <<lun, mreq, susp, power>>
  /\ wtry' = wtry + 1
  /\ mnt' = IF Files /\ "lazyumount" \notin Mut THEN mnt ELSE "no"
  /\ IF "ignorebusy" \in Mut THEN WGo("u_lun", "ok")
     ELSE IF wtry + 1 >= UmTries THEN WGo("u_back", "fail") ELSE WGo("u_mnt", "ok")
WLun ==                                       \* enable 0, write lun/file, read it back
  /\ wpc = "u_lun" /\ UNCHANGED <<mnt, mreq, susp, power, wtry>>
  /\ \/ cardIn /\ lun' = "live" /\ WGo("u_set", "ok")
     \/ UNCHANGED lun /\ WGo("u_back", "fail")
WSet ==                                       \* gadget_set
  /\ wpc = "u_set" /\ UNCHANGED <<mnt, lun, mreq, susp, power, wtry>>
  /\ \/ WGo("done", "ok")
     \/ IF Head(jobs).a = "storage" THEN WGo("u_back", "fail") ELSE WGo("done", "fail")
WBack ==                                      \* the way back: lun_close, gadget_set(CHARGE)
  /\ wpc = "u_back" /\ UNCHANGED <<mnt, mreq, susp, power, wtry>>
  /\ \/ lun' = "empty" /\ WGo("done", "fail")
     \/ lun # "empty" /\ UNCHANGED lun /\ WGo("done", "lent")
WSuspend ==                                   \* svc_power.c:suspend_work, write "mem"
  /\ wpc = "suspend" /\ UNCHANGED <<mnt, lun, mreq, power, wtry>>
  /\ \/ susp' = TRUE /\ WGo("asleep", "ok")
     \/ UNCHANGED susp /\ WGo("done", "fail")
WOff ==                                       \* svc_power.c:off_work
  /\ UNCHANGED <<mnt, lun, mreq, susp, wtry>>
  /\ \/ wpc = "off" /\ WGo("off2", "ok") /\ UNCHANGED power             \* flush, sync
     \/ wpc = "off2" /\ power' = "off" /\ UNCHANGED <<wpc, wrc>>        \* poweroff, recovery
     \/ wpc = "off2" /\ UNCHANGED power
        /\ IF Head(jobs).a = "recovery" THEN WGo("done", "fail") ELSE WGo("off3", "ok")
     \/ wpc = "off3" /\ power' = "off" /\ UNCHANGED <<wpc, wrc>>        \* halt: reboot(2)

WorkerDo == WMount \/ WGone \/ WEject \/ WClose \/ WDev \/ WMnt \/ WUmount \/ WLun \/ WSet \/ WBack
            \/ WSuspend \/ WOff
Worker == Run /\ WorkerDo /\ UNCHANGED WSame

(* sync() and umount2() on a broken card can wait in the kernel for ever *)
Hang ==
  /\ "hang" \in Feat /\ Run /\ wpc \in {"eject", "u_umount", "suspend", "off"} /\ wpc' = "hung"
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrc, wtry, pq, ply>>

-----------------------------------------------------------------------------
(* engine/player.c *)
Hold == "hold" \in Fix
(* player.c:on_service changes "lent" on the services thread, when the event is made and not
   when the control thread handles it: the newest of these events decides. *)
Held == LET S == {i \in 1..Len(pq) : pq[i].k \in {"rel", "res"}} IN
        IF ~Hold \/ S = {} THEN hold ELSE pq[CHOOSE i \in S : \A j \in S : j <= i].k = "rel"
PlHandle ==                                   \* control thread: ctl_service
  /\ Run /\ pq # <<>> /\ pq' = Tail(pq)
  /\ LET e == Head(pq) IN
     CASE e.k = "rel" -> hold' = Hold /\ want' = e.n /\ stopReq' = TRUE /\ UNCHANGED eng
       [] e.k = "off" -> stopReq' = TRUE /\ UNCHANGED <<hold, want, eng>>
       [] e.k = "jack" ->                     \* on_service pauses, ctl_route moves the port
            /\ UNCHANGED <<hold, want, stopReq>>
            /\ eng' = IF e.n = 0 THEN (IF "ignorejack" \in Mut THEN eng ELSE "none")
                      ELSE IF "rerouteresumes" \in Mut /\ mnt = "live" THEN "live" ELSE eng
       [] OTHER -> hold' = FALSE /\ UNCHANGED <<want, stopReq, eng>>  \* "res"; "note": nothing better to go by
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, scan>>

PlStop ==                                     \* ctl_let_go: eng_release, lib_scan_cancel
  /\ Run /\ stopReq
  /\ \/ eng # "none" /\ eng' = "none" /\ UNCHANGED <<scan, stopReq>>
     \/ scan # "none" /\ scan' = "none" /\ UNCHANGED <<eng, stopReq>>
     \/ eng = "none" /\ scan = "none" /\ want = 0 /\ stopReq' = FALSE /\ UNCHANGED <<eng, scan>>
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, pq, hold, want>>

(* ctl_service -> svc_audio_released. Before "join" player.c looked at no result and did not wait
   for the scan. "join": it answers only when both have let go, and after 2 s for the scan and
   2.5 s for the engine it gives no answer. The services then call the work off after 5 s. *)
PlGiveUp ==
  /\ "join" \in Fix /\ Run /\ want # 0 /\ (eng # "none" \/ scan # "none") /\ want' = 0
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, pq, hold, stopReq, eng, scan>>
PlAck ==
  /\ Run /\ want # 0 /\ ("join" \in Fix => eng = "none" /\ scan = "none")
  /\ cmds' = Append(cmds, [k |-> "rel", n |-> want]) /\ want' = 0 /\ stopReq' = FALSE
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, jobs, jrun, look, wrk, pq, hold, eng, scan>>

Play ==                                       \* pl_play -> eng_play: asks nobody
  /\ "play" \in Feat /\ Run /\ eng = "none" /\ mnt = "live" /\ cards /\ hp /\ ~Held /\ ~stopReq
  /\ sjack                                    \* only an output that svc_status lists
  /\ eng' = "live" /\ act' = ("idle" \in Feat)
  /\ UNCHANGED <<env, svcCard, svcUsb, offMode, offArmed, sjack, idle, idleBad, svcQ, look, wrk, pq,
                 hold, want, stopReq, scan>>
PlActivity ==                                 \* control: every 30 s while playing, svc_activity
  /\ "idle" \in Feat /\ Run /\ Playing /\ ~act /\ "noactivity" \notin Mut /\ act' = TRUE
  /\ UNCHANGED <<env, svcCard, svcUsb, offMode, offArmed, sjack, idle, idleBad, svcQ, look, wrk, pq, ply>>
StartScan ==
  /\ "scan" \in Feat /\ Run /\ scan = "none" /\ mnt = "live" /\ cards /\ ~Held /\ ~stopReq /\ scan' = "live"
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, pq, hold, want, stopReq, eng>>
EndUse(all) ==                                \* song or scan ends; a dead card gives read errors
  /\ Run
  /\ \/ eng \in all /\ eng' = "none" /\ UNCHANGED scan
     \/ scan \in all /\ scan' = "none" /\ UNCHANGED eng
  /\ UNCHANGED <<env, svcCard, svcUsb, svcOff, svcQ, look, wrk, pq, hold, want, stopReq>>

-----------------------------------------------------------------------------
Over == power = "off" /\ UNCHANGED vars
(* A healthy place to stop: nothing owed to anybody. Any other stop is a deadlock. *)
Rest == /\ Run /\ cmds = <<>> /\ jobs = <<>> /\ pq = <<>> /\ waiting = "no" /\ offMode = "no"
        /\ ~usbBusy /\ ~mounting /\ ~hold /\ mnt # "stale" /\ UNCHANGED vars
(* A worker that hangs stops card and USB work for good. Power off must still work. *)
Stuck == Run /\ wpc = "hung" /\ offMode = "no" /\ UNCHANGED vars
Svc  == SvcCmd \/ LookA \/ LookB \/ Released \/ ReleaseTimeout \/ OffDue \/ OffWatchdog
        \/ SvcJack \/ Dispatch \/ Done
Player == PlHandle \/ PlStop \/ PlAck \/ PlGiveUp
Next == Pull \/ Insert \/ SysMount \/ Jack \/ Wake \/ Crash \/ UserCmd
        \/ Svc \/ UsbWatch \/ IdleTick \/ Worker \/ Hang
        \/ Player \/ Play \/ PlActivity \/ StartScan \/ EndUse({"live", "stale"}) \/ Over \/ Rest \/ Stuck

Safety == Init /\ [][Next]_vars
Spec == /\ Safety
        /\ WF_vars(SvcCmd) /\ WF_vars(LookA) /\ WF_vars(LookB) /\ WF_vars(Released)
        /\ WF_vars(ReleaseTimeout) /\ WF_vars(OffDue) /\ WF_vars(wpc = "hung" /\ OffWatchdog) /\ WF_vars(SvcJack)
        /\ WF_vars(Dispatch) /\ WF_vars(Done) /\ WF_vars(Worker) /\ WF_vars(SysMount)
        /\ WF_vars(PlHandle) /\ WF_vars(PlStop) /\ WF_vars(PlAck) /\ WF_vars(EndUse({"stale"}))
        /\ WF_vars(Wake)

(* ---- safety ---- *)
TypeOK ==
  /\ mnt \in {"no", "live", "stale"} /\ lun \in {"empty", "live", "stale"} /\ mreq \in 0..2
  /\ usbMode \in {"charge", "storage"} /\ waiting \in {"no", "usb", "suspend", "job"}
  /\ offMode \in {"no", "off", "recovery"} /\ wrc \in {"ok", "fail", "lent"}
  /\ Len(jobs) <= MaxJobs + 1 /\ eng \in {"none", "live", "stale"} /\ scan \in {"none", "live", "stale"}
  /\ (jrun <=> wpc # "none")
NeverMountedAndLent == ~(lun = "live" /\ mnt = "live")
NeverOpenAndLent    == lun = "live" => eng # "live" /\ scan # "live"
NeverAsleepPlaying  == susp => ~Playing
IdleOffOnlyInSilence == ~idleBad
(* ---- liveness ---- *)
OffCompletes   == (offMode = "off") ~> (power = "off")
HoldEnds       == hold ~> (~hold \/ power = "off")
UsbSwitchEnds  == usbBusy ~> (~usbBusy \/ power = "off")
MountEnds      == mounting ~> (~mounting \/ power = "off")
StaleMountEnds == (mnt = "stale" /\ cardIn) ~> (mnt # "stale" \/ ~cardIn \/ power = "off")
LostOutputStops == (Playing /\ ~hp) ~> (~Playing \/ hp)
=============================================================================
