// hbc3000_program_ram @ 8040bc20


undefined4 hbc3000_program_ram(void)

{
  byte bVar1;
  uint uVar2;
  undefined4 uVar3;
  int iVar4;
  uint uVar5;
  byte *pbVar6;
  char *pcVar7;
  undefined4 uVar8;
  int iVar9;
  
  uVar3 = arch_local_irq_save();
  jtag_reset();
  iVar4 = jtag_read_code(0x11);
  printk(s_hbc3000_id_code_0x_x_8067bd34,iVar4);
  if (iVar4 == 0x900281b) {
    uVar5 = jtag_read_code(0x13);
    if ((uVar5 >> 8 == 0xf3) && ((uVar5 & 0xff) == 0x87)) {
      pcVar7 = s_pre_check_user_code_ok__x_8067bd5c;
    }
    else {
      iVar4 = 0;
      jtag_reset();
      jtag_write_inst(0x3c);
      jtag_write_inst(0x3c);
      jtag_write_inst(0x15);
      jtag_write_inst(5);
      jtag_write_inst(5);
      jtag_write_inst(0x3a);
      jtag_write_inst(0x15);
      jtag_write_inst(0x17);
      idle_to_shift_dr();
      __udelay(500);
      do {
        iVar9 = 0;
        pbVar6 = &DAT_806d1000 + iVar4 * 0x100;
        do {
          bVar1 = *pbVar6;
          jtag_gpio_set_value(DAT_807812cc,0);
          uVar5 = 7;
          do {
            uVar8 = DAT_807812c8;
            jtag_gpio_set_value(DAT_807812c8,0);
            uVar2 = uVar5 & 0x1f;
            uVar5 = uVar5 - 1;
            jtag_gpio_set_value(DAT_807812c4,((int)(uint)bVar1 >> uVar2 & 1U) != 0);
            jtag_gpio_set_value(uVar8,1);
          } while (uVar5 != 0xffffffff);
          iVar9 = iVar9 + 1;
          pbVar6 = &DAT_806d1000 + iVar4 * 0x100 + iVar9;
        } while (iVar9 != 0x100);
        iVar4 = iVar4 + 1;
      } while (iVar4 != 0xac);
      __udelay(500);
      jtag_tms(1);
      jtag_tms(1);
      jtag_tms(0);
      jtag_write_inst(0x3a);
      jtag_write_inst(2);
      jtag_reset();
      uVar5 = jtag_read_code(0x13);
      if ((uVar5 >> 8 == 0xf3) && ((uVar5 & 0xff) == 0x87)) {
        pcVar7 = s_user_code_ok__x_8067bd78;
      }
      else {
        printk(s_user_code_error___x__should_be___8067bd8c,uVar5,0xf3,0x87);
        uVar5 = jtag_read_code(0x41);
        pcVar7 = s_status_code___x_8067bdb4;
      }
    }
    uVar8 = 0;
    printk(pcVar7,uVar5);
  }
  else {
    printk(s_id_code_error_8067bd4c);
    uVar8 = 0xffffffff;
  }
  arch_local_irq_restore(uVar3);
  return uVar8;
}

