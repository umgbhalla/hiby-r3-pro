------------------------------- MODULE DisplayReach -------------------------------
(* Vacuity check for Display.tla: collects which steps and situations TLC really visits, and
   prints the wanted ones that no state shows. Use a Display_cfg file without its PROPERTIES and
   with CONSTRAINT See and POSTCONDITION Report added. Needs -workers 1. *)
EXTENDS Display, Sequences, TLC
Pcs == {"i0", "i1", "i2", "f0", "f1", "f2", "f3", "f5", "f5b", "f6", "c1", "p0", "p1", "p3", "p4", "p5", "p6", "p7"}
Sights ==
  {pc} \cup (IF run = "stopped" THEN {"stopped"} ELSE {}) \cup (IF run = "dead" THEN {"dead"} ELSE {})
  \cup {opc} \cup {gst} \cup (IF cont THEN {"resumed"} ELSE {}) \cup (IF cont /\ Dark THEN {"resumed in the dark"} ELSE {})
  \cup (IF InKernel THEN {"GET sleeps"} ELSE {}) \cup (IF wakePend # "none" THEN {"wake by " \o wakePend} ELSE {})
  \cup (IF click THEN {"click"} ELSE {}) \cup (IF long THEN {"held"} ELSE {}) \cup (IF lightDue THEN {"light due"} ELSE {})
  \cup (IF wantLight THEN {"light wanted"} ELSE {}) \cup (IF keyOff THEN {"off by key"} ELSE {})
  \cup (IF st[0] = QUEUED /\ st[1] = QUEUED THEN {"two queued"} ELSE {})
  \cup (IF \E i \in Bufs : st[i] = HELD /\ run = "dead" THEN {"buffer lost"} ELSE {})
  \cup (IF xfer # None /\ front # xfer THEN {"front moved while sending"} ELSE {})
ASSUME TLCSet(1, {})
See == Sights \subseteq TLCGet(1) \/ TLCSet(1, TLCGet(1) \cup Sights)
Report == PrintT(<<"SEEN", TLCGet(1)>>) /\ PrintT(<<"PCS NOT SEEN", Pcs \ TLCGet(1)>>)
=============================================================================
