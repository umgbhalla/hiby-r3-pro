// hbc3000_spi_write @ 8040c17c


void hbc3000_spi_write(uint param_1)

{
  bool bVar1;
  undefined4 uVar2;
  int iVar3;
  
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x30),0);
  iVar3 = 0xc;
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x2c),0);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x28),0);
  do {
    __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x2c),0);
    bVar1 = (param_1 & 0x800) == 0;
    if (bVar1) {
      uVar2 = *(undefined4 *)(DAT_807812e0 + 0x30);
    }
    else {
      uVar2 = *(undefined4 *)(DAT_807812e0 + 0x30);
    }
    __gpio_set_value(uVar2,!bVar1);
    __udelay(1000);
    __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x2c),1);
    iVar3 = iVar3 + -1;
    param_1 = (param_1 & 0x7fff) << 1;
    __udelay(1000);
  } while (iVar3 != 0);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x30),0);
  __gpio_set_value(*(undefined4 *)(DAT_807812e0 + 0x28),1);
  return;
}

