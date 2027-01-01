// hbc3000_probe @ 8040bf14


undefined4 hbc3000_probe(int param_1)

{
  undefined4 uVar1;
  int iVar2;
  undefined4 *puVar3;
  
  puVar3 = *(undefined4 **)(param_1 + 0x68);
  DAT_807812e0 = puVar3;
  if (puVar3 == (undefined4 *)0x0) {
    printk(s__HBC3K__hbc3000_init_fail__8067be08);
    uVar1 = 0xffffffff;
  }
  else {
    iVar2 = gpio_request(puVar3[6],s_JTAG_GPIO_PORT_TDI_8067be24);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[6],0);
      uVar1 = puVar3[7];
    }
    else {
      gpio_free();
      printk(s__HBC3K__JTAG_GPIO_PORT_TDI_error_8067be38);
      uVar1 = puVar3[7];
    }
    iVar2 = gpio_request(uVar1,s_JTAG_GPIO_PORT_TDO_8067be5c);
    if (iVar2 == 0) {
      gpio_direction_input(puVar3[7]);
      uVar1 = puVar3[8];
    }
    else {
      gpio_free();
      printk(s__HBC3K__JTAG_GPIO_PORT_TDO_error_8067be70);
      uVar1 = puVar3[8];
    }
    iVar2 = gpio_request(uVar1,s_JTAG_GPIO_PORT_TMS_8067be94);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[8],0);
      uVar1 = puVar3[9];
    }
    else {
      gpio_free();
      printk(s__HBC3K__JTAG_GPIO_PORT_TMS_error_8067bea8);
      uVar1 = puVar3[9];
    }
    iVar2 = gpio_request(uVar1,s_JTAG_GPIO_PORT_TCK_8067becc);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[9],0);
    }
    else {
      gpio_free();
      printk(s__HBC3K__JTAG_GPIO_PORT_TCK_error_8067bee0);
    }
    puVar3 = DAT_807812e0;
    iVar2 = gpio_request(DAT_807812e0[0xd],s_GPIO_HBC3000_PIN_RESET_8067bf04);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[0xd],0);
      uVar1 = puVar3[0xc];
    }
    else {
      gpio_free();
      printk(s__HBC3K__GPIO_HBC3000_PIN_RESET___8067bf1c,puVar3[0xd]);
      uVar1 = puVar3[0xc];
    }
    iVar2 = gpio_request(uVar1,s_GPIO_HBC3000_PIN_SDO_8067bf48);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[0xc],0);
      uVar1 = puVar3[0xb];
    }
    else {
      gpio_free();
      printk(s__HBC3K__GPIO_HBC3000_PIN_SDO_err_8067bf60);
      uVar1 = puVar3[0xb];
    }
    iVar2 = gpio_request(uVar1,s_GPIO_HBC3000_PIN_CLK_8067bf84);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[0xb],0);
      uVar1 = puVar3[10];
    }
    else {
      gpio_free();
      printk(s__HBC3K__GPIO_HBC3000_PIN_CLK_err_8067bf9c);
      uVar1 = puVar3[10];
    }
    iVar2 = gpio_request(uVar1,s_GPIO_HBC3000_PIN_CS_8067bfc0);
    if (iVar2 == 0) {
      gpio_direction_output(puVar3[10],1);
    }
    else {
      gpio_free();
      printk(s__HBC3K__GPIO_HBC3000_PIN_CS_erro_8067bfd4);
    }
    (*(code *)*DAT_807812e0)(DAT_807812e0,0);
    hbc3000_set_jtag_io(DAT_807812e0[7],DAT_807812e0[6],DAT_807812e0[9],DAT_807812e0[8]);
    printk(s__HBC3K__hbc3000_probe_finish__8067bff8);
    uVar1 = 0;
  }
  return uVar1;
}

