// slcd_mcu_command @ 8022e1f8


void slcd_mcu_command(uint param_1)

{
  int iVar1;
  
  iVar1 = 10000;
  do {
    iVar1 = iVar1 + -1;
    if ((*(uint *)(*(int *)(DAT_8077858c + 0x60) + 0xa8) & 1) == 0) {
LAB_8022e258:
      *(uint *)(*(int *)(DAT_8077858c + 0x60) + 0xac) = param_1 | 0x40000000;
      return;
    }
    if (iVar1 == -1) {
      dev_err(*(undefined4 *)(DAT_8077858c + 0x58),s_SLCDC_wait_busy_state_wrong_8063c584);
      goto LAB_8022e258;
    }
    __udelay(10);
  } while( true );
}

