// slcd_mcu_data @ 8022e28c


void slcd_mcu_data(undefined4 param_1)

{
  int iVar1;
  
  iVar1 = 10000;
  do {
    iVar1 = iVar1 + -1;
    if ((*(uint *)(*(int *)(DAT_8077858c + 0x60) + 0xa8) & 1) == 0) {
LAB_8022e2ec:
      *(undefined4 *)(*(int *)(DAT_8077858c + 0x60) + 0xac) = param_1;
      return;
    }
    if (iVar1 == -1) {
      dev_err(*(undefined4 *)(DAT_8077858c + 0x58),s_SLCDC_wait_busy_state_wrong_8063c584);
      goto LAB_8022e2ec;
    }
    __udelay(10);
  } while( true );
}

