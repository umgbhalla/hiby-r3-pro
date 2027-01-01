// hbc2500_enable @ 8040c6ac


void hbc2500_enable(void)

{
  int iVar1;
  int iVar2;
  
  printk(s__HBC3K__hbc3000_enabled_8067c0c0);
  if (DAT_807812e4 != '\0') {
    DAT_807812e8 = DAT_807812e8 & 0xfdff | 0xc00;
    hbc3000_spi_write(DAT_807812e8);
    return;
  }
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x30),0);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x2c),1);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x28),1);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x34),0);
  jz_gpio_set_func(0x24,6);
  (**(code **)(DAT_807812e0 + 8))(DAT_807812e0,1);
  for (iVar2 = 0x32; iVar2 != 0; iVar2 = iVar2 + -1) {
    __udelay(1000);
  }
  iVar2 = 0;
  do {
    printk(s__HBC3K__hbc3000_program_ram__d_8067c0dc,iVar2);
    iVar1 = hbc3000_program_ram();
    if (iVar1 == 0) break;
    (**(code **)(DAT_807812e0 + 8))(DAT_807812e0,0);
    msleep(1000);
    (**(code **)(DAT_807812e0 + 8))(DAT_807812e0,1);
    for (iVar1 = 0x32; iVar1 != 0; iVar1 = iVar1 + -1) {
      __udelay(1000);
    }
    iVar2 = iVar2 + 1;
  } while (iVar2 != 3);
  jz_gpio_set_func(0x24,1);
  if (iVar2 == 3) {
                    /* WARNING: Could not recover jumptable at 0x8040c85c. Too many branches */
                    /* WARNING: Treating indirect jump as call */
    (**(code **)(DAT_807812e0 + 8))(DAT_807812e0,0);
    return;
  }
  DAT_807812e8 = DAT_807812e8 & 0xfc7f | 0xc00;
  hbc3000_spi_write(DAT_807812e8);
  hbc3000_spi_write(DAT_807812ea | 0x400);
  hbc2500_set_samplerate(DAT_806dbc5c);
  DAT_807812e4 = 1;
  return;
}

