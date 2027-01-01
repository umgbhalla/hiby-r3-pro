// es9218_set_hp_bal_mode @ 80404ae4


void es9218_set_hp_bal_mode(undefined4 param_1)

{
  if (DAT_80780fe0 != 0) {
    if (*(int *)(DAT_80780fe0 + 0x54) == 0) {
      param_1 = 0;
    }
    *(undefined4 *)(DAT_80780fe0 + 0x58) = param_1;
  }
  return;
}

