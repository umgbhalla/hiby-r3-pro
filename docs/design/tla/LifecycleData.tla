--------------------------- MODULE LifecycleData ---------------------------
(* Four small machines that share no state. Pick one with SPECIFICATION.
     ApiSpec   events, list handles and pl_art pointers between player.c and the UI
     LibSpec   a rescan while lists are read, lib_add_file, scan cancel
     SetSpec   settings.txt: temp file, fsync, rename, power loss anywhere
     BootSpec  app/test/ui_data_player.sh: adb, crashes, debug UI
   Fix: repairs. {} is the code of commit 6bb0f64. In the working tree of 2027-01-02 02:25:
        "keep", "ticket", "gadget". Proposed only: "coalesce", "oneloop".
   Mut: mistakes put in on purpose. *)
EXTENDS Naturals, Sequences, FiniteSets
CONSTANTS Fix, Mut, QCap, MaxOpen, MaxArt, MaxState, MaxV, MaxLoss, MaxDie

VARIABLES q, slot, wj, wpc, out, cache, uiOpen, uiReady, uiPtr, uiPc, opens, states   \* Api
VARIABLES ix, freed, rpc, wr, spc, apc, mod, scanning, cancel, asked, scans, again           \* Lib
VARIABLES cdir, ddir, cdata, ddata, tpc, fd, cv, lock, val, next, safe, losses        \* Set
VARIABLES bpc, adbd, loops, gad, app, bad, began, esc, dies                           \* Boot

api  == <<q, slot, wj, wpc, out, cache, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
lib  == <<ix, freed, rpc, wr, spc, apc, mod, scanning, cancel, asked, scans, again>>
set  == <<cdir, ddir, cdata, ddata, tpc, fd, cv, lock, val, next, safe, losses>>
boot == <<bpc, adbd, loops, gad, app, bad, began, esc, dies>>
vars == <<api, lib, set, boot>>

-----------------------------------------------------------------------------
(* ApiSpec. engine/player.c and player_work.c, file times 00:11. One lock, pl_G.lk, so one
   action is one lock section. "STATE" stands for every event that is no hint (is_hint). *)
Slots == 1..2
Arts  == 1..MaxArt
NoOut == [t |-> "none", id |-> 0]
ApiInit ==
  /\ q = <<>> /\ slot = [s \in Slots |-> [st |-> "free", g |-> 0, val |-> 0]]
  /\ wj = <<>> /\ wpc = "idle" /\ out = NoOut
  /\ cache = [a \in Slots |-> [id |-> 0, st |-> "empty"]]
  /\ uiOpen = {} /\ uiReady = {} /\ uiPtr = {} /\ uiPc = "run" /\ opens = 0 /\ states = 0

Keys == {[t |-> "STATE", id |-> 0]} \cup [t : {"LIST"}, id : 1..MaxOpen] \cup [t : {"ART"}, id : Arts]
DropAt(s, i) == SubSeq(s, 1, i - 1) \o SubSeq(s, i + 1, Len(s))
First(s, P(_)) == CHOOSE i \in 1..Len(s) : P(s[i]) /\ \A j \in 1..(i - 1) : ~P(s[j])
Has(s, P(_)) == \E i \in 1..Len(s) : P(s[i])
(* player.c:pl_event_out, ev_room. Full: the oldest of the same type goes, else the oldest of
   all. So the one answer to pl_list_open can go.
   Fix "keep" (can_drop, in the tree now): the answer for a closed list goes first, then the same
   type, then the oldest, but never the answer of an open list. Needs QCap > Cardinality(Slots).
   Fix "coalesce": one place for each (type, id), so a queue as long as the number of
   different events can never be full. *)
Posted(e) ==
  LET same(x) == x.t = e.t
      equal(x) == x = e
      mayGo(x) == ~(x.t = "LIST" /\ \E h \in uiOpen : h.g = x.id)
      closed(x) == mayGo(x) /\ x.t = "LIST"
      sameGo(x) == mayGo(x) /\ x.t = e.t
  IN IF "keep" \in Fix
     THEN IF Len(q) < QCap THEN Append(q, e)
          ELSE IF Has(q, closed) THEN Append(DropAt(q, First(q, closed)), e)
          ELSE IF Has(q, sameGo) THEN Append(DropAt(q, First(q, sameGo)), e)
          ELSE IF Has(q, mayGo) THEN Append(DropAt(q, First(q, mayGo)), e)
          ELSE Append(Tail(q), e)
     ELSE IF "coalesce" \in Fix
     THEN IF Has(q, equal) THEN Append(DropAt(q, First(q, equal)), e) ELSE Append(q, e)
     ELSE IF Len(q) < QCap THEN Append(q, e)
     ELSE IF Has(q, same) THEN Append(DropAt(q, First(q, same)), e) ELSE Append(Tail(q), e)
MayPost == "blockwhenfull" \in Mut => Len(q) < QCap

OpenList ==                                   \* pl_list_open
  /\ uiPc = "run" /\ opens < MaxOpen
  /\ \E s \in Slots :
       /\ slot[s].st = "free"
       /\ slot' = [slot EXCEPT ![s] = [st |-> "wait", g |-> opens + 1, val |-> 0]]
       /\ wj' = Append(wj, [k |-> "list", s |-> s, g |-> opens + 1])
       /\ uiOpen' = uiOpen \cup {[s |-> s, g |-> opens + 1]}
  /\ opens' = opens + 1
  /\ UNCHANGED <<q, wpc, out, cache, uiReady, uiPtr, uiPc, states>>
CloseList ==                                  \* pl_list_close: closed = 1, pl_list_unref
  /\ uiPc = "run"
  /\ \E h \in uiOpen :
       /\ uiOpen' = uiOpen \ {h} /\ uiReady' = uiReady \ {h}
       /\ slot' = [slot EXCEPT ![h.s].st =        \* the job holds a reference until it is done
            IF slot[h.s].st = "wait" /\ "noref" \notin Mut THEN "closed" ELSE "free"]
  /\ UNCHANGED <<q, wj, wpc, out, cache, uiPtr, uiPc, opens, states>>
GetArt ==                                     \* pl_art: used = polls protects the slot
  /\ uiPc = "run"
  /\ \E i \in Arts :
       IF \E a \in Slots : cache[a] = [id |-> i, st |-> "ready"]
       THEN /\ uiPtr' = uiPtr \cup {[a |-> CHOOSE a \in Slots : cache[a] = [id |-> i, st |-> "ready"], id |-> i]}
            /\ UNCHANGED wj
       ELSE /\ ~Has(wj, LAMBDA x : x.k = "art") /\ wj' = Append(wj, [k |-> "art", s |-> 0, g |-> i])
            /\ UNCHANGED uiPtr
  /\ UNCHANGED <<q, slot, wpc, out, cache, uiOpen, uiReady, uiPc, opens, states>>
Poll ==                                       \* pl_poll: old art pointers end here
  /\ uiPc = "run"
  /\ uiPtr' = {}
  /\ IF q = <<>> THEN UNCHANGED <<q, uiReady>>
     ELSE /\ q' = Tail(q)
          /\ LET e == Head(q) IN
             uiReady' = IF e.t # "LIST" THEN uiReady
                        ELSE uiReady \cup {h \in uiOpen :
                             IF "nogen" \in Mut THEN h.s = (CHOOSE s \in Slots : e.s = s) ELSE h.g = e.id}
  /\ UNCHANGED <<slot, wj, wpc, out, cache, uiOpen, uiPc, opens, states>>
Shutdown ==                                   \* pl_shutdown: quit, then join
  /\ uiPc = "run" /\ uiPc' = "join" /\ uiPtr' = {}
  /\ UNCHANGED <<q, slot, wj, wpc, out, cache, uiOpen, uiReady, opens, states>>
Joined ==
  /\ uiPc = "join" /\ wpc = "gone" /\ uiPc' = "over"
  /\ UNCHANGED <<q, slot, wj, wpc, out, cache, uiOpen, uiReady, uiPtr, opens, states>>

WQuit ==                                      \* between two jobs
  /\ wpc = "idle" /\ uiPc = "join" /\ wpc' = "gone"
  /\ UNCHANGED <<q, slot, wj, out, cache, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
WTake ==
  /\ wpc = "idle" /\ uiPc = "run" /\ wj # <<>>
  /\ LET j == Head(wj) IN
     IF j.k = "list" THEN wpc' = "query" /\ UNCHANGED cache          \* lib_query_run
     ELSE \/ \E a \in Slots :                                        \* art_slot, pl_art_trim, load_art
               /\ cache[a].st # "loading"
               /\ "evictpinned" \in Mut \/ ~\E p \in uiPtr : p.a = a
               /\ cache' = [cache EXCEPT ![a] = [id |-> j.g, st |-> "loading"]] /\ wpc' = "art"
          \/ /\ \A a \in Slots : \E p \in uiPtr : p.a = a            \* all in use: say it failed
             /\ wpc' = "art" /\ UNCHANGED cache
  /\ UNCHANGED <<q, slot, wj, out, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
WList ==                                      \* run_job JOB_QUERY, then pl_list_unref
  /\ wpc = "query" /\ wpc' = "post" /\ wj' = Tail(wj)
  /\ LET j == Head(wj)
         ok == slot[j.s].st = "wait" IN
     /\ slot' = [slot EXCEPT ![j.s] = IF ok THEN [@ EXCEPT !.st = "ready", !.val = j.g] ELSE [@ EXCEPT !.st = "free"]]
     /\ out' = IF ok THEN (IF "nogen" \in Mut THEN [t |-> "LIST", id |-> j.g, s |-> j.s]
                                              ELSE [t |-> "LIST", id |-> j.g]) ELSE NoOut
  /\ UNCHANGED <<q, cache, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
WArt ==
  /\ wpc = "art" /\ wpc' = "post" /\ wj' = Tail(wj)
  /\ cache' = [a \in Slots |-> IF cache[a].st = "loading" THEN [cache[a] EXCEPT !.st = "ready"] ELSE cache[a]]
  /\ out' = [t |-> "ART", id |-> Head(wj).g]
  /\ UNCHANGED <<q, slot, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
WPost ==
  /\ wpc = "post" /\ (out = NoOut \/ MayPost)
  /\ q' = IF out = NoOut THEN q ELSE Posted(out)
  /\ wpc' = "idle" /\ out' = NoOut
  /\ UNCHANGED <<slot, wj, cache, uiOpen, uiReady, uiPtr, uiPc, opens, states>>
EngineEvent ==                                \* engine or services hook
  /\ uiPc = "run" /\ states < MaxState /\ MayPost
  /\ q' = Posted([t |-> "STATE", id |-> 0]) /\ states' = states + 1
  /\ UNCHANGED <<slot, wj, wpc, out, cache, uiOpen, uiReady, uiPtr, uiPc, opens>>

ApiWorker == WQuit \/ WTake \/ WList \/ WArt \/ WPost
ApiNext == /\ \/ OpenList \/ CloseList \/ GetArt \/ Poll \/ Shutdown \/ Joined \/ ApiWorker \/ EngineEvent
              \/ uiPc = "over" /\ UNCHANGED api
           /\ UNCHANGED <<lib, set, boot>>

HandleGood == \A h \in uiReady : slot[h.s] = [st |-> "ready", g |-> h.g, val |-> h.g]
ArtGood    == \A p \in uiPtr : cache[p.a] = [id |-> p.id, st |-> "ready"]
QueueFits  == Len(q) <= IF "coalesce" \in Fix THEN Cardinality(Keys) ELSE QCap
ListAnswered == \A g \in 1..MaxOpen :
  (\E h \in uiOpen : h.g = g) ~> (uiPc # "run" \/ ~\E h \in uiOpen \ uiReady : h.g = g)
ShutdownEnds == (uiPc = "join") ~> (uiPc = "over")

-----------------------------------------------------------------------------
(* LibSpec. library/lib_scan.c and lib_query.c. ix: number of the index in l->ix. *)
Readers == {"ui", "decode"}                   \* lib_list_rows on the UI thread, resolve on decode
LibInit ==
  /\ ix = 1 /\ freed = {} /\ rpc = [r \in Readers |-> 0] /\ wr = "none"   \* rpc: index in use, 0 none
  /\ spc = "idle" /\ apc = "idle" /\ mod = FALSE /\ scanning = FALSE
  /\ cancel = FALSE /\ asked = FALSE /\ scans = 0 /\ again = "no"
NoReaders == \A r \in Readers : rpc[r] = 0
WLock(me) == wr = "none" /\ NoReaders /\ apc # "rd" /\ wr' = me

RdLock(r) ==                                  \* lib_query.c:lib_list_rows, lib_get_track, lib_query_run
  /\ wr = "none" /\ rpc[r] = 0 /\ rpc' = [rpc EXCEPT ![r] = ix]
  /\ UNCHANGED <<ix, freed, wr, spc, apc, mod, scanning, cancel, asked, scans, again>>
RdUnlock(r) ==
  /\ rpc[r] # 0 /\ rpc' = [rpc EXCEPT ![r] = 0]
  /\ UNCHANGED <<ix, freed, wr, spc, apc, mod, scanning, cancel, asked, scans, again>>

ScanPost ==                                   \* player_work.c:pl_scan_start: a thread is made
  /\ spc = "idle" /\ scans < 2 /\ spc' = "queued" /\ scans' = scans + 1 /\ asked' = FALSE
  /\ UNCHANGED <<ix, freed, rpc, wr, apc, mod, scanning, cancel, again>>
PostAgain ==                                  \* pl_scan_start while one runs: scan_again = 1
  /\ spc # "idle" /\ again # "yes" /\ again' = "yes" /\ scans < 3 /\ scans' = scans + 1
  /\ UNCHANGED <<ix, freed, rpc, wr, spc, apc, mod, scanning, cancel, asked>>
CancelScan ==                                 \* lib_scan.c:lib_scan_cancel, any thread
  /\ spc # "idle" /\ cancel' = TRUE /\ asked' = TRUE
  /\ again' = IF again = "no" \/ "ticket" \in Fix THEN "no" ELSE "old"   \* old: asked for before the cancel
  /\ UNCHANGED <<ix, freed, rpc, wr, spc, apc, mod, scanning, scans>>
SGo(a, b) == spc = a /\ spc' = b
ScanStep ==                                   \* lib_scan.c:lib_scan, one line each
  \/ SGo("queued", "clear") /\ scanning' = TRUE
       /\ UNCHANGED <<ix, freed, rpc, wr, apc, mod, cancel, asked, scans, again>>
  \/ SGo("clear", "barrier")
       /\ cancel' = (IF "ticket" \in Fix THEN cancel ELSE FALSE)    \* atomic_store(&l->cancel, 0)
       /\ UNCHANGED <<ix, freed, rpc, wr, apc, mod, scanning, asked, scans, again>>
  \/ SGo("barrier", "walk") /\ UNCHANGED wr
       /\ ("nobarrier" \in Mut \/ (wr = "none" /\ NoReaders /\ apc # "rd"))  \* wrlock, old = ix, unlock
       /\ UNCHANGED <<ix, freed, rpc, apc, mod, scanning, cancel, asked, scans, again>>
  \/ spc = "walk" /\ spc' \in {"walk", "swap"} /\ (cancel => spc' = "swap") \* carry_over, finish
       /\ UNCHANGED <<ix, freed, rpc, wr, apc, mod, scanning, cancel, asked, scans, again>>
  \/ SGo("swap", "swapped")
       /\ (IF "noswaplock" \in Mut THEN UNCHANGED wr ELSE WLock("scan"))
       /\ ix' = ix + 1
       /\ UNCHANGED <<freed, rpc, apc, mod, scanning, cancel, asked, scans, again>>
  \/ SGo("swapped", "free") /\ wr' = (IF wr = "scan" THEN "none" ELSE wr)
       /\ UNCHANGED <<ix, freed, rpc, apc, mod, scanning, cancel, asked, scans, again>>
  \/ SGo("free", "save") /\ freed' = freed \cup {ix - 1}
       /\ UNCHANGED <<ix, rpc, wr, apc, mod, scanning, cancel, asked, scans, again>>
  \/ spc = "save" /\ spc' = (IF again = "no" THEN "idle" ELSE "queued")     \* scan_main: do ... while (again)
       /\ scanning' = FALSE /\ asked' = (again = "old") /\ again' = "no"
       /\ cancel' = (IF "ticket" \in Fix THEN FALSE ELSE cancel)    \* lib_ix_save reads l->ix without the lock
       /\ UNCHANGED <<ix, freed, rpc, wr, apc, mod, scans>>
AGo(a, b) == apc = a /\ apc' = b
AddFile ==                                    \* lib_scan.c:lib_add_file
  \/ AGo("idle", "rd") /\ wr = "none" /\ UNCHANGED <<wr, mod>>
  \/ AGo("rd", "meta") /\ UNCHANGED <<wr, mod>>
  \/ AGo("meta", "locked") /\ WLock("add") /\ UNCHANGED mod
  \/ apc = "locked" /\ UNCHANGED wr
       /\ (IF scanning THEN apc' = "unlock" /\ UNCHANGED mod ELSE apc' = "change" /\ mod' = TRUE)
  \/ AGo("change", "unlock") /\ mod' = FALSE /\ UNCHANGED wr
  \/ AGo("unlock", "idle") /\ wr' = "none" /\ UNCHANGED mod
AddStep == AddFile /\ UNCHANGED <<ix, freed, rpc, spc, scanning, cancel, asked, scans, again>>
LibNext == /\ \/ \E r \in Readers : RdLock(r) \/ RdUnlock(r)
              \/ ScanPost \/ PostAgain \/ CancelScan \/ ScanStep \/ AddStep
           /\ UNCHANGED <<api, set, boot>>

NoFreedRead  == \A r \in Readers : rpc[r] \notin freed
NoTornRead   == mod => NoReaders /\ spc \notin {"walk", "save"}
CancelHeard  == (spc = "walk" /\ asked) => cancel
(* A writer gets the lock only if the readers leave a gap again and again (assumed). musl lets
   new readers in while a writer waits, so without the assumption TLC shows starvation. *)
ScanEnds     == ([]<>NoReaders) => ((spc = "barrier") ~> (spc \in {"idle", "queued"}))

-----------------------------------------------------------------------------
(* SetSpec. services/settings.c:save; lib_util.c:lib_write_atomic does the same steps.
   cdir, cdata: what programs see. ddir, ddata: what is on the flash. The kernel may write
   names and contents back in any order. *)
Inodes  == 1..4
Savers  == {"worker", "main"}                 \* flush job and cfg_close
Full(v) == [v |-> v, full |-> TRUE]
Part(v) == [v |-> v, full |-> FALSE]
SetInit ==
  /\ cdir = [main |-> 1, tmp |-> 0] /\ ddir = cdir
  /\ cdata = [i \in Inodes |-> Full(0)] /\ ddata = cdata
  /\ tpc = [t \in Savers |-> "idle"] /\ fd = [t \in Savers |-> 0] /\ cv = [t \in Savers |-> 0]
  /\ lock = "none" /\ val = 0 /\ next = 1 /\ safe = 0 /\ losses = 0
T(t, a, b) == tpc[t] = a /\ tpc' = [tpc EXCEPT ![t] = b]
Free == {i \in Inodes : i \notin {cdir.main, cdir.tmp, ddir.main, ddir.tmp} /\ \A t \in Savers : fd[t] # i}
Saver(t) ==
  \/ T(t, "idle", "unlink") /\ cdata[cdir.main] # Full(val)         \* cfg_flush: file_lock, changes # saved
       /\ (IF "nolock" \in Mut THEN UNCHANGED lock ELSE lock = "none" /\ lock' = t)
       /\ cv' = [cv EXCEPT ![t] = val] /\ UNCHANGED <<cdir, ddir, cdata, ddata, fd, safe>>
  \/ T(t, "unlink", "create")
       /\ cdir' = (IF "inplace" \in Mut THEN cdir ELSE [cdir EXCEPT !.tmp = 0])
       /\ UNCHANGED <<ddir, cdata, ddata, fd, cv, lock, safe>>
  \/ T(t, "create", "write")
       /\ (IF "inplace" \in Mut
          THEN /\ fd' = [fd EXCEPT ![t] = cdir.main] /\ UNCHANGED cdir
               /\ cdata' = [cdata EXCEPT ![cdir.main] = Part(cv[t])]
          ELSE LET i == CHOOSE x \in Free : \A y \in Free : x <= y IN
                 /\ cdir.tmp = 0                                     \* O_EXCL
                 /\ cdir' = [cdir EXCEPT !.tmp = i] /\ fd' = [fd EXCEPT ![t] = i]
                 /\ cdata' = [cdata EXCEPT ![i] = Part(cv[t])])
       /\ ddata' = (IF "inplace" \in Mut THEN ddata                 \* a new file: nothing on flash yet
                    ELSE [ddata EXCEPT ![cdir'.tmp] = Part(0)])
       /\ UNCHANGED <<ddir, cv, lock, safe>>
  \/ T(t, "create", "unlock") /\ UNCHANGED <<cdir, ddir, cdata, ddata, fd, cv, lock, safe>>  \* open failed
  \/ T(t, "write", "fsync") /\ cdata' = [cdata EXCEPT ![fd[t]] = Full(cv[t])]
       /\ UNCHANGED <<cdir, ddir, ddata, fd, cv, lock, safe>>
  \/ T(t, "write", "undo") /\ UNCHANGED <<cdir, ddir, cdata, ddata, fd, cv, lock, safe>>     \* flash full
  \/ T(t, "fsync", "rename")
       /\ ddata' = (IF "nofsync" \in Mut THEN ddata ELSE [ddata EXCEPT ![fd[t]] = cdata[fd[t]]])
       /\ UNCHANGED <<cdir, ddir, cdata, fd, cv, lock, safe>>
  \/ T(t, "fsync", "undo") /\ UNCHANGED <<cdir, ddir, cdata, ddata, fd, cv, lock, safe>>
  \/ T(t, "rename", "dirsync")
       /\ cdir' = (IF "inplace" \in Mut \/ cdir.tmp = 0 THEN cdir ELSE [main |-> cdir.tmp, tmp |-> 0])
       /\ UNCHANGED <<ddir, cdata, ddata, fd, cv, lock, safe>>
  \/ T(t, "rename", "undo") /\ UNCHANGED <<cdir, ddir, cdata, ddata, fd, cv, lock, safe>>
  \/ T(t, "dirsync", "unlock") /\ UNCHANGED <<cdir, cdata, ddata, fd, cv, lock>>
       /\ \/ ddir' = cdir /\ safe' = cv[t]
          \/ UNCHANGED <<ddir, safe>>                                \* its failure is ignored
  \/ T(t, "undo", "unlock") /\ cdir' = (IF "inplace" \in Mut THEN cdir ELSE [cdir EXCEPT !.tmp = 0])
       /\ UNCHANGED <<ddir, cdata, ddata, fd, cv, lock, safe>>
  \/ T(t, "unlock", "idle") /\ fd' = [fd EXCEPT ![t] = 0] /\ lock' = "none"
       /\ cv' = [cv EXCEPT ![t] = 0]
       /\ UNCHANGED <<cdir, ddir, cdata, ddata, safe>>
SaveStep == \E t \in Savers : Saver(t) /\ UNCHANGED <<val, next, losses>>
CfgSet ==                                     \* settings.c:cfg_set, any thread, no lock
  /\ next <= MaxV /\ val' = next /\ next' = next + 1
  /\ UNCHANGED <<cdir, ddir, cdata, ddata, tpc, fd, cv, lock, safe, losses>>
WriteBack ==                                  \* the kernel, in any order
  /\ \/ \E n \in {"main", "tmp"} : ddir' = [ddir EXCEPT ![n] = cdir[n]] /\ UNCHANGED ddata
     \/ \E i \in Inodes \ Free : ddata' = [ddata EXCEPT ![i] = cdata[i]] /\ UNCHANGED ddir
  /\ UNCHANGED <<cdir, cdata, tpc, fd, cv, lock, val, next, safe, losses>>
Reset == /\ tpc' = [t \in Savers |-> "idle"] /\ fd' = [t \in Savers |-> 0] /\ lock' = "none"
         /\ losses < MaxLoss /\ losses' = losses + 1 /\ UNCHANGED <<ddir, ddata, next, safe>>
         /\ cv' = [t \in Savers |-> 0]
PowerLoss ==
  /\ Reset /\ cdir' = ddir /\ cdata' = ddata /\ val' = ddata[ddir.main].v
KillApp == Reset /\ UNCHANGED <<cdir, cdata>> /\ val' = cdata[cdir.main].v
SetNext == (SaveStep \/ CfgSet \/ WriteBack \/ PowerLoss \/ KillApp) /\ UNCHANGED <<api, lib, boot>>

WholeFile  == cdata[cdir.main].full /\ ddata[ddir.main].full
NotOlder   == ddata[ddir.main].v >= safe      \* once save() saw the directory on flash
SaveEnds   == \A t \in Savers : (tpc[t] # "idle") ~> (tpc[t] = "idle")

-----------------------------------------------------------------------------
(* BootSpec. app/test/ui_data_player.sh, with /sbin/adbserver.sh (loop: adbd; sleep 1).
   gad: the USB gadget: "off" (enable 0) or "adb" (on, adb among its functions). *)
BootInit ==
  /\ bpc = IF "appfirst" \in Mut THEN "pick" ELSE "adb0"
  /\ app = "none" /\ bad = 0 /\ dies = 0 /\ esc \in BOOLEAN
  /\ \/ adbd = FALSE /\ loops = 0 /\ gad = "off" /\ began = FALSE
     \/ adbd = TRUE /\ loops = 1 /\ gad = "adb" /\ began = TRUE       \* S11_adb_always ran before
StartAdb(from, to) ==                         \* start_adb
  /\ bpc = from /\ bpc' = to /\ UNCHANGED <<adbd, app, bad, esc, dies>>
  /\ IF "gadget" \in Fix
     THEN IF adbd /\ gad = "adb" THEN UNCHANGED <<loops, gad, began>>  \* alive, enabled, has adb
          ELSE /\ gad' = "adb" /\ began' = TRUE
               /\ loops' = (IF adbd \/ ("oneloop" \in Fix /\ loops > 0) THEN loops ELSE loops + 1)
     ELSE IF adbd THEN UNCHANGED <<loops, gad, began>>               \* pidof adbd && return
     ELSE /\ gad' = "adb" /\ loops' = loops + 1 /\ began' = TRUE
AdbdUp == /\ loops > 0 /\ ~adbd /\ adbd' = TRUE /\ UNCHANGED <<bpc, loops, gad, app, bad, began, esc, dies>>
AdbdDies == /\ adbd /\ dies < MaxDie /\ adbd' = FALSE /\ dies' = dies + 1
            /\ UNCHANGED <<bpc, loops, gad, app, bad, began, esc>>
Escape == /\ bpc = "esc" /\ bpc' = (IF esc THEN "stock" ELSE "pick")
          /\ UNCHANGED <<adbd, loops, gad, app, bad, began, esc, dies>>
Pick == /\ bpc = "pick"
        /\ \/ bad < 3 /\ app' = "ui" /\ bpc' = "run"
           \/ app' = "dbg" /\ bpc' = "run" /\ bad >= 3
           \/ bad >= 3 /\ UNCHANGED app /\ bpc' = "hold"              \* rdbg is missing
        /\ UNCHANGED <<adbd, loops, gad, bad, began, esc, dies>>
UsbWork == /\ app = "ui"                      \* svc_usb.c:gadget_set, enable 0 ... enable 1
           /\ gad' = IF gad = "adb" THEN "off" ELSE "adb"
           /\ UNCHANGED <<bpc, adbd, loops, app, bad, began, esc, dies>>
AppEnds == /\ bpc = "run" /\ app' = "none"
           /\ \/ app = "ui" /\ bad' \in {3, bad + 1, 0} /\ bpc' = "adb1"   \* exit 0, early crash, late crash
              \/ app = "dbg" /\ UNCHANGED bad /\ bpc' \in {"adb1", "hold"}
           /\ UNCHANGED <<adbd, loops, gad, began, esc, dies>>
Sleep == /\ bpc = "sleep" /\ bpc' = (IF "stockoncrash" \in Mut /\ bad >= 3 THEN "stock" ELSE "pick")
         /\ UNCHANGED <<adbd, loops, gad, app, bad, began, esc, dies>>
BootNext == /\ \/ StartAdb("adb0", "esc") \/ AdbdUp \/ AdbdDies \/ Escape \/ Pick \/ UsbWork \/ AppEnds
               \/ StartAdb("adb1", "sleep") \/ Sleep \/ StartAdb("hold", "held")
               \/ bpc \in {"held", "stock"} /\ UNCHANGED boot
            /\ UNCHANGED <<api, lib, set>>

AdbBeforeApp == app # "none" => began
StockOnlyOnRequest == bpc = "stock" => esc
AdbBack      == bpc \in {"sleep", "held"} => gad = "adb"
OneAdbLoop   == loops <= 1
DebugReached == (bad >= 3) ~> (app = "dbg" \/ bpc = "held")
AdbdReturns  == (~adbd /\ bpc = "run") ~> adbd

-----------------------------------------------------------------------------
InitAll == ApiInit /\ LibInit /\ SetInit /\ BootInit
Only    == ~esc /\ ~adbd                     \* one start state for the other three machines
ApiSpec  == InitAll /\ Only /\ [][ApiNext]_vars
            /\ WF_vars(Poll /\ UNCHANGED <<lib, set, boot>>) /\ WF_vars(ApiWorker /\ UNCHANGED <<lib, set, boot>>)
            /\ WF_vars(Joined /\ UNCHANGED <<lib, set, boot>>)
LibSpec  == InitAll /\ Only /\ [][LibNext]_vars
            /\ WF_vars(ScanStep /\ spc # "walk" /\ UNCHANGED <<api, set, boot>>)
            /\ SF_vars(ScanStep /\ UNCHANGED <<api, set, boot>>)
            /\ WF_vars(ScanStep /\ spc' # "walk" /\ UNCHANGED <<api, set, boot>>)
            /\ WF_vars(AddStep /\ UNCHANGED <<api, set, boot>>)
            /\ \A r \in Readers : WF_vars(RdUnlock(r) /\ UNCHANGED <<api, set, boot>>)
SetSpec  == InitAll /\ Only /\ [][SetNext]_vars
            /\ \A t \in Savers : WF_vars(tpc[t] # "idle" /\ Saver(t) /\ UNCHANGED <<val, next, losses, api, lib, boot>>)
BootSpec == InitAll /\ [][BootNext]_vars
            /\ WF_vars((StartAdb("adb0", "esc") \/ Escape \/ Pick \/ AppEnds \/ StartAdb("adb1", "sleep") \/ Sleep
                        \/ StartAdb("hold", "held")) /\ UNCHANGED <<api, lib, set>>)
            /\ WF_vars(AdbdUp /\ UNCHANGED <<api, lib, set>>)
=============================================================================
