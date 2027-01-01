------------------------------ MODULE Display ------------------------------
(* HiBy R3 Pro: what reaches the panel, and when the light is on.            *)
(* Modelled code, app/halo/port/:                                            *)
(*   hiby_display.c   init, band, present, wait_eof, sleep, backlight        *)
(*   halo_hiby.cpp    halo_hiby_frame_at, sync_display_state, app_update     *)
(*   halo_system.cpp  halo_system_tick, halo_system_activity, enter_off ...  *)
(*   halo_input.cpp   input thread, sleep/wake latch                         *)
(* Kernel jzfb queue: docs/re/k03-te-vsync.md section 4, docs/re/k01-lcdc.md *)
(* One action = one ioctl, one lock section, one shared read/write, or local *)
(* code that no other thread, interrupt or signal can see into.              *)
(* Follows the code of commit 6791cdd. Display code is that of 6166cef plus  *)
(* "hold power = power off".                                                 *)
(* This proves the MODEL within its bounds, not the C code. See Display.md.  *)
EXTENDS Naturals, FiniteSets

CONSTANTS
  Regions,      \* parts of the screen that change separately, e.g. {1,2}
  Inputs,       \* touch and idle time exist
  Power,        \* the power key exists too
  HeldFinger,   \* a resting finger keeps sending samples
  Bright,       \* the UI may call halo_brightness from update
  HoldKey,      \* the power key may be held for 1.5 s (HALO_PWR_LONG)
  Kills,        \* the app may be killed at any step and is then restarted
  Stops,        \* "no", "idle": SIGSTOP only outside present(), "any"
  Stalls,       \* a transfer may outlast wait_eof's 700 ms
  GetFails,     \* GET_EMPTY_BUF may return an error
  Underrun,     \* a FIFO underrun raises the lcdc interrupt in mid transfer
  Checks,       \* keep the safety observers; FALSE makes liveness-only runs small
  Track,        \* follow one change, to show animation never starves it
  (* Proposed fixes. FALSE = the code as it is. *)
  FixArm,       \* enter_off arms the input latch before the light goes off,
                \* and a waking press drops a click not read yet
  FixDarkCont,  \* SIGCONT also handled while dark, and no light before it is
  FixBoot,      \* init sets light_due: no light before the first frame
  (* Deliberate mistakes. FALSE = the code as it is. The first five were in
     the code before 6166cef. *)
  MutNeed,      \* present only when something was drawn or need_present
  MutNoCont,    \* no SIGCONT handler
  MutDirect,    \* hw_backlight_now also writes sysfs itself
  MutRelease,   \* releases and samples count as activity in the dark too
  MutClick,     \* the press that wakes still gives a click
  MutNoWait,    \* START without waiting for the transfer in flight
  MutOneOwed,   \* damage owed only to the buffer used next
  MutFifo,      \* assumes GET alternates: writes the other buffer
  MutLightEarly,\* light on wake, before the frame is on the panel
  MutDarkWrite, \* halo_brightness and hiby_display_backlight write in the dark too
  MutNoStart,   \* no START at init
  MutNoInval    \* no invalidate on init: trusts the old framebuffer

Bufs == {0, 1}
None == 2
FREE == 0  HELD == 1  QUEUED == 2  ACTIVE == 3

VARIABLES
  (* kernel *)
  st, front, lastGet, pend, xfer,
  (* contents, always relative to what the app wants to show now *)
  bufStale, panelStale, lit,
  (* hiby_display.c *)
  owed, dirty, inflight, eofNew, cur, lightDue,
  (* halo_hiby.cpp, halo_system.cpp *)
  run, pc, gst, age, keyOff, need, seen, act, cont,
  (* halo_input.cpp, guarded by g_mu *)
  finger, pkey, inAsleep, wakePend, statNew, click, suppress, held, long,
  (* the other program that draws while we are stopped *)
  opc, oEof,
  (* observers *)
  last, picked, mine, bad, wantLight, slept, pressWoke, mk, mkBuf, quiet

kern  == <<st, front, lastGet, pend, xfer>>
image == <<bufStale, panelStale>>
disp  == <<owed, dirty, inflight, eofNew, cur, lightDue>>
frame == <<need, seen, act, cont>>
power == <<gst, age, keyOff>>
hold  == <<held, long>>     \* k.long_sent of the power key; HALO_PWR_LONG pending
input == <<finger, pkey, inAsleep, wakePend, statNew, click, suppress, hold>>
other == <<opc, oEof>>
order == <<last, picked, mine>>
watch == <<wantLight, slept, pressWoke>>
mark  == <<mk, mkBuf>>
vars  == <<kern, image, lit, disp, frame, power, input, other, order, watch,
           mark, run, pc, bad, quiet>>

Flag(c, name) == IF c /\ Checks THEN {name} ELSE {}
Min(a, b) == IF a < b THEN a ELSE b
Free == {i \in Bufs : st[i] = FREE}
Lowest(S) == CHOOSE i \in S : \A j \in S : i <= j
KernelIdle == xfer = None /\ (pend = 0 \/ \A i \in Bufs : st[i] # QUEUED)
On == gst # "off"                \* halo_display_is_on

---------------------------------------------------------------------------
Init ==
  /\ st = [i \in Bufs |-> FREE] /\ front = 0 /\ lastGet = 0 /\ pend = 0
  /\ xfer = None
  /\ bufStale = [i \in Bufs |-> Regions] /\ panelStale = Regions /\ lit = FALSE
  /\ owed = [i \in Bufs |-> {}] /\ dirty = FALSE /\ inflight = FALSE
  /\ eofNew = FALSE /\ cur = 0 /\ lightDue = FALSE
  /\ run = "run" /\ pc = "i0" /\ gst = "on" /\ age = 0 /\ keyOff = FALSE
  /\ need = FALSE /\ seen = TRUE /\ act = FALSE /\ cont = FALSE
  /\ finger = FALSE /\ pkey = FALSE /\ inAsleep = FALSE /\ wakePend = "none"
  /\ statNew = FALSE /\ click = FALSE /\ suppress = FALSE
  /\ held = FALSE /\ long = FALSE
  /\ opc = "none" /\ oEof = TRUE
  /\ last = 0 /\ picked = TRUE /\ mine = FALSE /\ bad = {} /\ wantLight = FALSE
  /\ slept = FALSE /\ pressWoke = FALSE /\ mk = FALSE /\ mkBuf = {}
  /\ quiet = FALSE

---------------------------------------------------------------------------
(* KERNEL *)

(* ioctl START_DMA 0x80230040: queues the last buffer taken, ignores its
   argument. m: this is a frame of our app. pend is capped: only "how many more than are queued" matters. *)
Start(m) ==
  /\ st' = [st EXCEPT ![lastGet] = QUEUED]
  /\ pend' = Min(pend + 1, 3)
  /\ IF Checks THEN last' = lastGet /\ picked' = FALSE /\ mine' = m
               ELSE UNCHANGED order
  /\ UNCHANGED <<front, lastGet, xfer>>

(* vsync_handler 0x8022df58: refresh edge. Lowest queued buffer first; the
   old front is freed whatever its state was. *)
TE ==
  /\ xfer = None /\ pend > 0
  /\ LET q == {i \in Bufs : st[i] = QUEUED} IN
     IF q = {} THEN /\ pend' = 0
                    /\ UNCHANGED <<st, front, xfer, picked, bad>>
     ELSE LET i == Lowest(q) IN
       /\ st' = [j \in Bufs |-> IF j = i THEN ACTIVE
                                ELSE IF j = front THEN FREE ELSE st[j]]
       /\ front' = i /\ xfer' = i /\ pend' = pend - 1
       /\ picked' = (picked \/ i = last)
       /\ bad' = bad \cup Flag(mine /\ picked /\ i # last, "older after newer")
  /\ UNCHANGED <<lastGet, image, lit, disp, frame, power, input, other, last, mine,
                 watch, mark, run, pc, quiet>>

(* vsync_handler at a refresh edge while the controller still sends (steps 4 to
   10 in docs/re/k03-te-vsync.md 2.2): the next buffer is made the front one and
   the old front is freed, but nothing is started and pend stays. EOF then frees
   the new front unsent. *)
TEbusy ==
  /\ xfer # None /\ pend > 0
  /\ LET q == {i \in Bufs : st[i] = QUEUED} IN
     IF q = {} THEN pend' = 0 /\ UNCHANGED <<st, front>>
     ELSE LET i == Lowest(q) IN
       /\ st' = [j \in Bufs |-> IF j = i THEN ACTIVE
                                ELSE IF j = front THEN FREE ELSE st[j]]
       /\ front' = i /\ UNCHANGED pend
  /\ UNCHANGED <<lastGet, xfer, image, lit, disp, frame, power, input, other, order,
                 watch, mark, run, pc, bad, quiet>>

(* The same interrupt line also reports a FIFO underrun (OFU), which raises the
   count that hiby_display.c:eof_count reads although the frame is not out yet. *)
OFU ==
  /\ Underrun /\ xfer # None /\ ~eofNew /\ ~quiet /\ eofNew' = TRUE /\ oEof' = TRUE
  /\ UNCHANGED <<kern, image, lit, owed, dirty, inflight, cur, lightDue, frame, power,
                 input, opc, order, watch, mark, run, pc, bad, quiet>>

(* jzfb_irq_handler 0x8022e0a0: transfer finished, lcdc count goes up. *)
EOF ==
  /\ xfer # None
  /\ st' = [st EXCEPT ![front] = FREE] /\ xfer' = None
  /\ panelStale' = bufStale[xfer]
  /\ eofNew' = TRUE /\ oEof' = TRUE
  /\ IF mk /\ xfer \in mkBuf THEN mk' = FALSE /\ mkBuf' = {}
                             ELSE UNCHANGED mark
  /\ UNCHANGED <<front, lastGet, pend, bufStale, lit, owed, dirty, inflight, cur,
       lightDue, frame, power, input, opc, order, watch, run, pc, bad, quiet>>

---------------------------------------------------------------------------
(* APP: shared pieces *)

LightOn == /\ lit' = TRUE
           /\ wantLight' = FALSE
StaleLight == Flag(~lit /\ panelStale # {}, "light over old picture")

(* halo_system.cpp:hw_backlight_now -> hiby_display.c:hiby_display_backlight,
   which writes sysfs only when no light is due. *)
BacklightNow ==
  IF ~MutDirect /\ (lightDue \/ (FixDarkCont /\ cont))
  THEN UNCHANGED <<lit, wantLight>> /\ bad' = bad
  ELSE LightOn /\ bad' = bad \cup StaleLight

(* halo_system.cpp:enter_off -> hw_display_off -> hiby_display_sleep(1).
   The input latch is armed later, in F3 or F5b. *)
Arm == inAsleep' = TRUE /\ wakePend' = IF inAsleep THEN wakePend ELSE "none"
EnterOff == /\ gst' = "off" /\ lit' = FALSE /\ lightDue' = FALSE
            /\ age' = 2
            /\ IF FixArm THEN Arm ELSE UNCHANGED <<inAsleep, wakePend>>

Invalidate == /\ owed' = [i \in Bufs |-> Regions] /\ dirty' = TRUE

(* halo_system.cpp:wake_from_idle. From off: hw_display_on. *)
WakeFromIdle ==
  /\ gst' = "on" /\ age' = 0 /\ keyOff' = FALSE
  /\ IF gst = "off"
     THEN /\ Invalidate
          /\ bad' = bad \cup Flag(slept, "sleep undone without the power key")
                        \cup (IF MutLightEarly THEN StaleLight ELSE {})
          /\ IF MutLightEarly THEN lightDue' = FALSE /\ LightOn
                              ELSE lightDue' = TRUE /\ UNCHANGED <<lit, wantLight>>
     ELSE /\ UNCHANGED <<owed, dirty, lightDue>>
          /\ IF gst = "dim" THEN BacklightNow
                            ELSE UNCHANGED <<lit, wantLight, bad>>

Go(l) == pc' = l
Running == run = "run"

---------------------------------------------------------------------------
(* APP: start. backend_init -> hiby_display_init, halo_system_init *)

(* hiby_display.c:hiby_display_init: eof_seen = eof_count() *)
I0 == /\ pc = "i0" /\ eofNew' = FALSE /\ inflight' = ~MutNoStart /\ Go("i1")
      /\ UNCHANGED <<kern, image, lit, owed, dirty, cur, lightDue, frame,
           power, input, other, order, watch, mark, run, bad, quiet>>
(* hiby_display_init: START before the first GET, then invalidate *)
I1 == /\ pc = "i1" /\ Go("i2")
      /\ IF MutNoStart THEN UNCHANGED <<kern, order>> ELSE Start(FALSE)
      /\ IF MutNoInval THEN owed' = owed /\ dirty' = TRUE ELSE Invalidate
      /\ UNCHANGED <<image, lit, inflight, eofNew, cur, lightDue, frame,
           power, input, other, watch, mark, run, bad, quiet>>
(* hiby_display_init: sigaction(SIGCONT). halo_system_init: hw_backlight_now
   before any frame. halo_input_init: reset_state_locked. halo_begin:
   need_present = true. *)
I2 == /\ pc = "i2" /\ Go("f0")
      /\ IF FixBoot THEN lightDue' = TRUE /\ UNCHANGED <<lit, bad>>
         ELSE /\ lit' = TRUE /\ UNCHANGED lightDue
              /\ bad' = bad \cup Flag(~lit /\ panelStale # {}, "boot light")
      /\ need' = MutNeed /\ seen' = TRUE
      /\ inAsleep' = FALSE /\ wakePend' = "none" /\ statNew' = FALSE
      /\ click' = FALSE /\ suppress' = FALSE /\ held' = FALSE /\ long' = FALSE
      /\ UNCHANGED <<kern, image, owed, dirty, inflight, eofNew, cur, act, cont,
           power, finger, pkey, other, order, watch, mark, run, quiet>>

---------------------------------------------------------------------------
(* APP: one frame, halo_hiby.cpp:halo_hiby_frame_at *)

Dark == gst = "off"

(* halo_input_stats (locked): touch_samples, touch_repeats, key_edges (a key
   RELEASE counts too). In the dark it is read and dropped. *)
F0 == /\ pc = "f0" /\ Go("f1") /\ statNew' = FALSE
      /\ act' = (statNew /\ (~Dark \/ MutRelease))
      /\ UNCHANGED <<kern, image, lit, disp, need, seen, cont, power, finger, pkey,
           inAsleep, wakePend, click, suppress, hold, other, order, watch, mark, run, bad,
           quiet>>

(* if (activity && !was_dark) halo_system_activity, then halo_system_tick's
   idle timers. Local code, one step per light write. *)
F1a == /\ pc = "f1" /\ act /\ act' = FALSE /\ WakeFromIdle /\ UNCHANGED pc
       /\ inAsleep' = FALSE
       /\ UNCHANGED <<kern, image, inflight, eofNew, cur, need, seen, cont, finger,
            pkey, wakePend, statNew, click, suppress, hold, other, order, slept, pressWoke,
            mark, run, quiet>>
F1 == /\ pc = "f1" /\ ~act /\ Go("f2")
      /\ CASE On /\ age = 2 ->
                EnterOff /\ UNCHANGED <<bad, wantLight, keyOff>>
           [] gst = "on" /\ age = 1 ->
                /\ gst' = "dim" /\ BacklightNow
                /\ UNCHANGED <<age, keyOff, lightDue, inAsleep, wakePend>>
           [] OTHER -> UNCHANGED <<power, lit, lightDue, bad, wantLight, inAsleep,
                                   wakePend>>
      /\ UNCHANGED <<kern, image, owed, dirty, inflight, eofNew, cur, frame, finger,
           pkey, statNew, click, suppress, hold, other, order, slept, pressWoke, mark, run,
           quiet>>

(* halo_input.cpp:halo_input_take_wake (locked). After a power-key off only
   the power key counts (g_key_off). act is "inw". *)
F2 == /\ pc = "f2" /\ Go("f3") /\ wakePend' = "none"
      /\ act' = (wakePend = "pwr" \/ (wakePend = "touch" /\ ~keyOff))
      /\ UNCHANGED <<kern, image, lit, disp, need, seen, cont, power, finger, pkey,
           inAsleep, statNew, click, suppress, hold, other, order, watch, mark, run, bad,
           quiet>>

(* halo_system_tick, rest: wake or activity, then set_input_asleep (locked;
   arming drops flags from before the sleep). *)
F3 == /\ pc = "f3" /\ Go("f5") /\ act' = FALSE
      /\ IF act THEN WakeFromIdle
                ELSE UNCHANGED <<power, owed, dirty, lightDue, lit, wantLight, bad>>
      /\ IF Dark /\ ~act THEN Arm
                         ELSE inAsleep' = FALSE /\ UNCHANGED wakePend
      /\ UNCHANGED <<kern, image, inflight, eofNew, cur, need, seen, cont, finger,
           pkey, statNew, click, suppress, hold, other, order, slept, pressWoke, mark, run,
           quiet>>

(* halo_pwr_event (locked), then halo_system.cpp:halo_system_screen_off:
   enter_off; then, in its own lock section, set_input_asleep(true).
   Held: power_off_now does the same, then starts /sbin/poweroff (not modelled). *)
F5 == /\ pc = "f5" /\ click' = FALSE /\ long' = FALSE
      /\ IF click \/ long
         THEN /\ Go("f5b") /\ keyOff' = TRUE /\ wantLight' = FALSE
              /\ IF On THEN /\ EnterOff /\ slept' = Checks
                            /\ bad' = bad \cup Flag(pressWoke /\ ~long,
                                                 "waking press slept again")
                       ELSE UNCHANGED <<gst, age, lit, lightDue, inAsleep, wakePend,
                                        slept, bad>>
         ELSE /\ Go("f6")
              /\ UNCHANGED <<power, lit, lightDue, inAsleep, wakePend, slept,
                             wantLight, bad>>
      /\ UNCHANGED <<kern, image, owed, dirty, inflight, eofNew, cur, frame, finger,
           pkey, statNew, suppress, held, other, order, pressWoke, mark, run, quiet>>
F5b == /\ pc = "f5b" /\ Go("f6") /\ Arm
       /\ UNCHANGED <<kern, image, lit, disp, frame, power, finger, pkey, statNew,
            click, suppress, hold, other, order, watch, mark, run, bad, quiet>>

(* update changes some regions; sync_display_state; render_bands ->
   hiby_display.c:hiby_display_band (owe to both buffers); then present() in
   every frame while on. halo_brightness may also be called from update. *)
F6 == /\ pc = "f6"
      /\ \E C \in (IF quiet THEN {{}} ELSE SUBSET Regions) :
         LET inval == On /\ ~seen               \* sync_display_state, wake
             n == MutNeed /\ (need \/ inval)
         IN
         /\ seen' = On
         /\ bufStale' = [i \in Bufs |-> bufStale[i] \cup C]
         /\ panelStale' = panelStale \cup C
         /\ owed' = [i \in Bufs |->
               IF inval THEN Regions
               ELSE IF MutOneOwed /\ i # Lowest(IF Free = {} THEN Bufs ELSE Free)
                    THEN owed[i] ELSE owed[i] \cup C]
         /\ dirty' = (dirty \/ inval \/ C # {})
         /\ IF Track /\ ~mk /\ On /\ C # {}
            THEN \/ mk' = TRUE /\ mkBuf' = {}
                 \/ UNCHANGED mark
            ELSE IF ~On THEN mk' = FALSE /\ mkBuf' = {} ELSE UNCHANGED mark
         /\ IF On /\ (~MutNeed \/ C # {} \/ n) THEN Go("p0")
            ELSE IF FixDarkCont /\ cont /\ ~On THEN Go("d0") ELSE Go("f0")
         /\ need' = (n /\ ~On)
      /\ \/ UNCHANGED <<lit, wantLight, bad>>
         \/ Bright /\ On /\ ~quiet /\ BacklightNow
         \/ Bright /\ MutDarkWrite /\ ~On /\ ~quiet /\ LightOn /\ UNCHANGED bad
      /\ UNCHANGED <<kern, inflight, eofNew, cur, lightDue, act, cont, power, input,
           other, order, slept, pressWoke, run, quiet>>
(* Proposed (FixDarkCont): after SIGCONT in the dark, switch the light off
   again. The buffers are repaired at the next present. *)
D0 == /\ pc = "d0" /\ Go("f0") /\ lit' = FALSE
      /\ UNCHANGED <<kern, image, disp, frame, power, input, other, order, watch, mark,
           run, bad, quiet>>

---------------------------------------------------------------------------
(* APP: hiby_display.c:hiby_display_present. *)

Resumed == cont /\ ~MutNoCont

(* if (resumed): START, usleep(40000) (two refreshes, so the other program's
   frames are gone), invalidate, light due. *)
C0 == /\ pc = "p0" /\ Resumed /\ cont' = FALSE /\ Start(FALSE) /\ Go("c1")
      /\ UNCHANGED <<image, lit, disp, need, seen, act, power, input, other, watch,
           mark, run, bad, quiet>>
C1 == /\ pc = "c1" /\ KernelIdle /\ Go("p0")
      /\ eofNew' = FALSE /\ inflight' = FALSE /\ Invalidate /\ lightDue' = TRUE
      /\ UNCHANGED <<kern, image, lit, cur, frame, power, input, other, order, watch,
           mark, run, bad, quiet>>

(* From here to START all signals are blocked, but SIGKILL and SIGSTOP cannot
   be. ioctl GET_EMPTY_BUF 0x8022ff58: lowest free buffer, or sleep in the
   kernel (cannot be killed there) until one is free. *)
P0 == /\ pc = "p0" /\ ~Resumed
      /\ \/ /\ dirty /\ Free # {}
            /\ LET i == Lowest(Free) IN
               /\ st' = [st EXCEPT ![i] = HELD] /\ lastGet' = i
               /\ cur' = IF MutFifo THEN 1 - cur ELSE i
            /\ Go("p1")
         \/ /\ ~dirty \/ (GetFails /\ ~quiet)
            /\ Go("p6") /\ UNCHANGED <<st, lastGet, cur>>
      /\ UNCHANGED <<front, pend, xfer, image, lit, owed, dirty, inflight, eofNew,
           lightDue, frame, power, input, other, order, watch, mark, run, bad, quiet>>

(* The row loop with put8: one owed region per step. *)
P1 == /\ pc = "p1" /\ owed[cur] # {}
      /\ \E r \in owed[cur] :
         /\ bufStale' = [bufStale EXCEPT ![cur] = @ \ {r}]
         /\ owed' = [owed EXCEPT ![cur] = @ \ {r}]
         /\ bad' = bad \cup Flag(xfer = cur \/ st[cur] = QUEUED,
                                 "write to a buffer being sent")
      /\ UNCHANGED <<kern, panelStale, lit, dirty, inflight, eofNew, cur, lightDue,
           frame, power, input, other, order, watch, mark, run, pc, quiet>>
P2 == /\ pc = "p1" /\ owed[cur] = {} /\ Go("p3")
      /\ mkBuf' = IF mk THEN mkBuf \cup {cur} ELSE mkBuf
      /\ UNCHANGED <<kern, image, lit, disp, frame, power, input, other, order, watch,
           mk, run, bad, quiet>>

(* hiby_display.c:wait_eof. Gives up after 700 ms: when no transfer is coming,
   or (Stalls) when one is later than that. *)
Waited == ~inflight \/ eofNew \/ MutNoWait
TimedOut == ~Waited /\ (KernelIdle \/ (Stalls /\ ~quiet))
P3 == /\ pc = "p3" /\ (Waited \/ TimedOut) /\ inflight' = FALSE /\ Go("p4")
      /\ UNCHANGED <<kern, image, lit, owed, dirty, eofNew, cur, lightDue, frame,
           power, input, other, order, watch, mark, run, bad, quiet>>
(* eof_seen = eof_count() *)
P4 == /\ pc = "p4" /\ eofNew' = FALSE /\ inflight' = TRUE /\ Go("p5")
      /\ UNCHANGED <<kern, image, lit, owed, dirty, cur, lightDue, frame, power,
           input, other, order, watch, mark, run, bad, quiet>>
(* ioctl START_DMA; dirty = 0 *)
P5 == /\ pc = "p5" /\ Start(TRUE) /\ Go("p6") /\ dirty' = FALSE
      /\ bad' = bad \cup Flag(bufStale[lastGet] # {}, "sent a wrong picture")
      /\ UNCHANGED <<image, lit, owed, inflight, eofNew, cur, lightDue, frame, power,
           input, other, watch, mark, run, quiet>>
(* if (light_due && !dirty) { wait_eof(); light(level); } *)
P6 == /\ pc = "p6" /\ cur' = (IF MutFifo THEN cur ELSE 0)
      /\ IF lightDue /\ ~dirty
         THEN /\ (Waited \/ TimedOut) /\ inflight' = FALSE /\ Go("p7")
         ELSE /\ UNCHANGED inflight /\ Go("f0")
      /\ UNCHANGED <<kern, image, lit, owed, dirty, eofNew, lightDue, frame, power,
           input, other, order, watch, mark, run, bad, quiet>>
P7 == /\ pc = "p7" /\ lightDue' = FALSE /\ LightOn /\ Go("f0")
      /\ bad' = bad \cup StaleLight
      /\ UNCHANGED <<kern, image, owed, dirty, inflight, eofNew, cur, frame, power,
           input, other, order, slept, pressWoke, mark, run, quiet>>

App == /\ Running
       /\ (I0 \/ I1 \/ I2 \/ C0 \/ C1 \/ D0 \/ F0 \/ F1a \/ F1 \/ F2 \/ F3 \/ F5 \/ F5b
           \/ F6 \/ P0 \/ P1 \/ P2 \/ P3 \/ P4 \/ P5 \/ P6 \/ P7)

---------------------------------------------------------------------------
(* INPUT THREAD and the user. halo_input.cpp: each commit is one g_mu section *)

Live == Inputs /\ Running /\ ~quiet /\ pc \notin {"i0", "i1", "i2"}

(* touch_begin_frame_locked + touch_push_locked. Power wins over touch. *)
TouchDown ==
  /\ Live /\ ~finger /\ finger' = TRUE /\ statNew' = TRUE
  /\ wakePend' = (IF inAsleep /\ wakePend = "none" THEN "touch" ELSE wakePend)
  /\ wantLight' = (wantLight \/ (Dark /\ ~keyOff))
  /\ UNCHANGED <<pkey, inAsleep, click, suppress, hold, slept, pressWoke>>
(* touch_push_locked for a new sample, touch_timers_locked for a repeat *)
TouchHeld ==
  /\ Live /\ HeldFinger /\ finger /\ ~statNew /\ statNew' = TRUE
  /\ UNCHANGED <<finger, pkey, inAsleep, wakePend, click, suppress, hold, watch>>
(* touch_lift_locked: counted in touch_lifts, which frame_at does not read *)
TouchUp ==
  /\ Live /\ finger /\ finger' = FALSE
  /\ UNCHANGED <<pkey, inAsleep, wakePend, statNew, click, suppress, hold, watch>>
(* key_commit_locked, KEY_POWER pressed *)
PowerDown ==
  /\ Live /\ Power /\ ~pkey /\ pkey' = TRUE /\ statNew' = TRUE
  /\ wakePend' = (IF inAsleep THEN "pwr" ELSE wakePend)
  /\ suppress' = (inAsleep /\ ~MutClick)
  /\ slept' = FALSE /\ wantLight' = (wantLight \/ Dark)
  /\ pressWoke' = (Dark /\ Checks)
  /\ click' = (click /\ ~(FixArm /\ inAsleep)) /\ held' = FALSE
  /\ UNCHANGED <<finger, inAsleep, long>>
(* key_timers_locked, or the release that comes after 1.5 s. It also counts for
   the press that woke the screen. *)
PowerHeld ==
  /\ Live /\ HoldKey /\ pkey /\ ~held /\ held' = TRUE /\ long' = TRUE
  /\ UNCHANGED <<finger, pkey, inAsleep, wakePend, statNew, click, suppress, watch>>
(* key_commit_locked, KEY_POWER released: key_edges++ and HALO_PWR_CLICK *)
PowerUp ==
  /\ Live /\ pkey /\ pkey' = FALSE /\ statNew' = TRUE
  /\ click' = (click \/ (~suppress /\ ~held)) /\ suppress' = FALSE
  /\ UNCHANGED <<finger, inAsleep, wakePend, hold, watch>>

User == /\ (TouchDown \/ TouchHeld \/ TouchUp \/ PowerDown \/ PowerHeld \/ PowerUp)
        /\ UNCHANGED <<kern, image, lit, disp, frame, power, other, order, mark, run,
                       pc, bad, quiet>>

(* Time since the last activity: 1 = past the dim limit, 2 = past the off limit *)
Time == /\ Inputs /\ Running /\ age < 2 /\ age' = age + 1
        /\ UNCHANGED <<kern, image, lit, disp, frame, gst, keyOff, input, other, order,
                       watch, mark, run, pc, bad, quiet>>

(* From some point on nothing outside happens any more. *)
Quiet == /\ ~quiet /\ Running /\ quiet' = TRUE
         /\ UNCHANGED <<kern, image, lit, disp, frame, power, input, other, order,
                        watch, mark, run, pc, bad>>

---------------------------------------------------------------------------
(* SIGKILL or crash, restart by app/test/ui_data_player.sh, SIGSTOP, SIGCONT.
   SIGSTOP in the first two steps of init is left out (see Display.md). *)

InKernel == pc = "p0" /\ dirty /\ Free = {} /\ ~Resumed    \* msleep loop, no signal check

Kill ==
  /\ Kills /\ Running /\ ~quiet /\ ~InKernel /\ run' = "dead" /\ pc' = "i0"
  /\ owed' = [i \in Bufs |-> {}] /\ dirty' = FALSE /\ inflight' = FALSE
  /\ eofNew' = FALSE /\ cur' = 0 /\ lightDue' = FALSE
  /\ gst' = "on" /\ age' = 0 /\ keyOff' = FALSE /\ need' = FALSE /\ seen' = TRUE
  /\ act' = FALSE /\ cont' = FALSE
  /\ finger' = FALSE /\ pkey' = FALSE /\ inAsleep' = FALSE /\ wakePend' = "none"
  /\ statNew' = FALSE /\ click' = FALSE /\ suppress' = FALSE
  /\ held' = FALSE /\ long' = FALSE
  /\ bufStale' = [i \in Bufs |-> Regions] /\ panelStale' = Regions
  /\ wantLight' = FALSE /\ slept' = FALSE /\ pressWoke' = FALSE
  /\ mk' = FALSE /\ mkBuf' = {}
  /\ UNCHANGED <<kern, lit, other, order, bad, quiet>>
Restart ==
  /\ run = "dead" /\ KernelIdle /\ run' = "run"   \* the wrapper sleeps 2 s first
  /\ UNCHANGED <<kern, image, lit, disp, frame, power, input, other, order, watch,
                 mark, pc, bad, quiet>>

Stop ==
  /\ Running /\ ~quiet /\ ~InKernel /\ pc \notin {"i0", "i1"}
  /\ \/ Stops = "any"
     \/ Stops = "idle" /\ pc \notin {"c1", "p1", "p3", "p4", "p5", "p6", "p7"}
  /\ run' = "stopped" /\ wantLight' = FALSE
  /\ UNCHANGED <<kern, image, lit, disp, frame, power, input, other, order, slept,
                 pressWoke, mark, pc, bad, quiet>>
Cont ==
  /\ run = "stopped" /\ opc = "none" /\ run' = "run" /\ cont' = TRUE
  /\ UNCHANGED <<kern, image, lit, disp, need, seen, act, power, input,
                 other, order, watch, mark, pc, bad, quiet>>

(* The other program follows the same rules: START, then GET, draw, wait,
   START. It may die anywhere and may leave the light on or off. Starting a
   program takes longer than the frames still queued (KernelIdle). *)
OtherRest == UNCHANGED <<disp, frame, power, input, watch, mark, run, pc, bad, quiet>>
Other ==
  /\ run = "stopped" /\ OtherRest
  /\ \/ /\ opc = "none" /\ KernelIdle /\ opc' = "o1" /\ oEof' = FALSE /\ Start(FALSE)
        /\ UNCHANGED <<image, lit>>
     \/ /\ opc = "o1" /\ Free # {} /\ opc' = "o2"
        /\ st' = [st EXCEPT ![Lowest(Free)] = HELD] /\ lastGet' = Lowest(Free)
        /\ UNCHANGED <<front, pend, xfer, order, image, lit, oEof>>
     \/ /\ opc = "o2" /\ opc' = "o3"
        /\ bufStale' = [bufStale EXCEPT ![lastGet] = Regions]
        /\ UNCHANGED <<kern, order, panelStale, lit, oEof>>
     \/ /\ opc = "o3" /\ (oEof \/ KernelIdle) /\ opc' = "o1" /\ oEof' = FALSE /\ Start(FALSE)
        /\ UNCHANGED <<image, lit>>
     \/ /\ opc # "none" /\ lit' = ~lit /\ UNCHANGED <<kern, order, image, other>>
OtherDies ==
  /\ opc # "none" /\ ~(opc = "o1" /\ Free = {}) /\ opc' = "none" /\ oEof' = TRUE
  /\ OtherRest /\ UNCHANGED <<kern, order, image, lit>>

Next == App \/ TE \/ TEbusy \/ OFU \/ EOF \/ User \/ Time \/ Quiet \/ Kill \/ Restart
        \/ Stop \/ Cont \/ Other \/ OtherDies

Fairness == WF_vars(App) /\ WF_vars(TE) /\ WF_vars(EOF) /\ WF_vars(Restart)
Spec == Init /\ [][Next]_vars /\ Fairness

---------------------------------------------------------------------------
(* SAFETY *)
TypeOK ==
  /\ st \in [Bufs -> 0..3] /\ front \in Bufs /\ lastGet \in Bufs /\ pend \in 0..3
  /\ xfer \in {0, 1, None} /\ panelStale \subseteq Regions
  /\ bufStale \in [Bufs -> SUBSET Regions] /\ owed \in [Bufs -> SUBSET Regions]
  /\ gst \in {"on", "dim", "off"} /\ age \in 0..2
  /\ run \in {"run", "stopped", "dead"}

NoOldFrame     == "older after newer" \notin bad
FrameIsRight   == "sent a wrong picture" \notin bad
NoTear         == "write to a buffer being sent" \notin bad
NoStaleLight   == "light over old picture" \notin bad
NoBootLight    == "boot light" \notin bad
SleepHolds     == "sleep undone without the power key" \notin bad
WakeHolds      == "waking press slept again" \notin bad
(* Damage not written yet is always owed: no silent loss. *)
OwedCovers == (run = "run" /\ ~cont /\ pc \notin {"i0", "i1", "c1"}) =>
                 \A i \in Bufs : bufStale[i] \subseteq owed[i]
(* Dark means dark, unless another program owned the screen. *)
OffIsDark == (run = "run" /\ gst = "off" /\ Stops = "no") => ~lit

(* LIVENESS *)
Settled == \/ gst = "off" /\ ~lit
           \/ gst # "off" /\ lit /\ panelStale = {}
(* Once the outside is quiet, the panel ends up right, and stays so. *)
Converges == <>[](quiet => Settled)
(* A power press on a dark screen, or a touch after an idle off, gives light. *)
TouchWakes == wantLight ~> ~wantLight
(* During endless animation, a given change still reaches the panel. *)
ChangeShown == mk ~> ~mk
=============================================================================
