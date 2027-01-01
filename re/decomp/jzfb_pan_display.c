// jzfb_pan_display @ 8022e15c


undefined4 jzfb_pan_display(undefined4 param_1,int param_2)

{
  uint uVar1;
  int *piVar2;
  
  uVar1 = DAT_807785ac;
  piVar2 = *(int **)(param_2 + 0x264);
  if (*piVar2 == 0) {
    printk(s_pan_display__lcd_is_disable__8063c564);
    return 0xffffffea;
  }
  if (*(int *)(piVar2[0x17] + 0x78) == 0) {
    *(uint *)(piVar2[0x18] + 0xa4) = *(uint *)(piVar2[0x18] + 0xa4) | 6;
  }
  else {
    if (DAT_807785ac < 2) {
      (&DAT_8077859c)[DAT_807785ac + 2] = 2;
      DAT_807785b4 = uVar1;
    }
    DAT_80778594 = DAT_80778594 + 1;
  }
  return 0;
}

