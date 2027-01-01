// es9218_get_current_out_flag @ 80404b08


undefined4 es9218_get_current_out_flag(void)

{
  undefined4 uVar1;
  
  uVar1 = 0;
  if ((DAT_80780fe0 != 0) && (*(int *)(DAT_80780fe0 + 0x54) != 0)) {
    uVar1 = *(undefined4 *)(DAT_80780fe0 + 0x58);
  }
  return uVar1;
}

