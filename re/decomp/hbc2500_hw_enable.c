// hbc2500_hw_enable @ 8001207c


undefined4 hbc2500_hw_enable(undefined4 param_1,int param_2)

{
  int iVar1;
  
  if (param_2 == 0) {
    __gpio_set_value(0x2b);
    iVar1 = 0xb;
    while (iVar1 = iVar1 + -1, iVar1 != 0) {
      __udelay(1000);
    }
    __gpio_set_value(0x48,0);
    printk(s_HBC2500_power_off__80613424);
  }
  else {
    printk(s_HBC2500_power_on__80613410);
    __gpio_set_value(0x48,1);
    iVar1 = 0xb;
    while (iVar1 = iVar1 + -1, iVar1 != 0) {
      __udelay(1000);
    }
    __gpio_set_value(0x2b,1);
  }
  return 0;
}

