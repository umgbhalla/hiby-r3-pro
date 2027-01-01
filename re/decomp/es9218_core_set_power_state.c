// es9218_core_set_power_state @ 80405084


int es9218_core_set_power_state(int param_1,int param_2)

{
  int iVar1;
  uint uVar2;
  undefined4 uVar3;
  char *pcVar4;
  undefined4 *puVar5;
  int iVar6;
  uint local_20 [2];
  int local_18;
  
  iVar1 = *(int *)(param_1 + 0x14);
  if (param_2 == iVar1) {
    return 0;
  }
  if (param_2 == 0) {
    *(undefined4 *)(param_1 + 0x5c) = 0;
    *(undefined4 *)(param_1 + 0x10) = 0;
    if (*(uint *)(param_1 + 0x48) < 0x100) {
      __gpio_set_value();
      iVar1 = *(int *)(param_1 + 0x54);
    }
    else {
      iVar1 = *(int *)(param_1 + 0x54);
    }
    if (iVar1 == 1) {
      if (*(uint *)(param_1 + 0x4c) < 0x100) {
        __gpio_set_value(*(uint *)(param_1 + 0x4c),0);
        uVar2 = *(uint *)(param_1 + 0x50);
      }
      else {
        uVar2 = *(uint *)(param_1 + 0x50);
      }
      if (uVar2 < 0x100) {
        __gpio_set_value(uVar2,0);
      }
    }
    if (*(int *)(param_1 + 100) != 0) {
      *(undefined4 *)(param_1 + 0x14) = 3;
      return -0xb;
    }
    if ((*(int *)(param_1 + 0x14) != 1) && (*(int *)(param_1 + 0x14) != 3)) {
      return 0;
    }
    local_18 = regulator_bulk_disable(4,param_1 + 0x18);
    if (local_18 < 0) {
      *(undefined4 *)(param_1 + 0x14) = 2;
    }
    else {
      *(undefined4 *)(param_1 + 0x14) = 0;
    }
    iVar1 = 0x1f;
    while (iVar1 = iVar1 + -1, iVar1 != 0) {
      __udelay(1000);
    }
    return local_18;
  }
  if (param_2 != 1) {
    trap(0x3000);
    return 0;
  }
  if ((iVar1 == 3) || (iVar1 == 1)) {
    uVar2 = *(uint *)(param_1 + 0x48);
  }
  else {
    iVar1 = regulator_bulk_enable(4,param_1 + 0x18);
    iVar6 = 0x1f;
    if (iVar1 < 0) {
      *(undefined4 *)(param_1 + 0x14) = 2;
      return iVar1;
    }
    while (iVar6 = iVar6 + -1, iVar6 != 0) {
      __udelay(1000);
    }
    uVar2 = *(uint *)(param_1 + 0x48);
  }
  *(undefined4 *)(param_1 + 0x14) = 1;
  if (uVar2 < 0x100) {
    __gpio_set_value(uVar2,0);
    iVar1 = *(int *)(param_1 + 0x54);
  }
  else {
    iVar1 = *(int *)(param_1 + 0x54);
  }
  if ((iVar1 == 1) && (*(uint *)(param_1 + 0x4c) < 0x100)) {
    __gpio_set_value(*(uint *)(param_1 + 0x4c),0);
  }
  __udelay(2000);
  if (*(uint *)(param_1 + 0x48) < 0x100) {
    __gpio_set_value(*(uint *)(param_1 + 0x48),1);
    iVar1 = *(int *)(param_1 + 0x54);
  }
  else {
    iVar1 = *(int *)(param_1 + 0x54);
  }
  iVar6 = 0x15;
  if (iVar1 != 1) goto LAB_804051a4;
  if (*(uint *)(param_1 + 0x4c) < 0x100) {
    __gpio_set_value(*(uint *)(param_1 + 0x4c),1);
    iVar6 = 0x15;
    goto LAB_804051a4;
  }
  for (iVar6 = 0x14; iVar6 != 0; iVar6 = iVar6 + -1) {
    __udelay(1000);
LAB_804051a4:
  }
  if (*(int *)(param_1 + 0x54) == 1) {
    if (*(int *)(param_1 + 0x58) == 1) {
      uVar2 = *(uint *)(param_1 + 0x50);
      uVar3 = 1;
      if (0xff < uVar2) {
        uVar3 = *(undefined4 *)(param_1 + 0xc);
        goto LAB_80405214;
      }
    }
    else {
      if (*(uint *)(param_1 + 0x4c) < 0x100) {
        __gpio_set_value(*(uint *)(param_1 + 0x4c),0);
        uVar2 = *(uint *)(param_1 + 0x50);
      }
      else {
        uVar2 = *(uint *)(param_1 + 0x50);
      }
      if (0xff < uVar2) {
        uVar3 = *(undefined4 *)(param_1 + 0xc);
        goto LAB_80405214;
      }
      uVar3 = 0;
    }
    __gpio_set_value(uVar2,uVar3);
    uVar3 = *(undefined4 *)(param_1 + 0xc);
  }
  else {
    uVar3 = *(undefined4 *)(param_1 + 0xc);
  }
LAB_80405214:
  regmap_read(uVar3,0x40,local_20);
  if ((local_20[0] & 0x8c) == 0x8c) {
    *(undefined4 *)(param_1 + 0x74) = 1;
    pcVar4 = s_DAC_is_es9219_80679418;
  }
  else {
    *(undefined4 *)(param_1 + 0x74) = 0;
    pcVar4 = s_DAC_is_es9218_80679428;
  }
  printk(pcVar4);
  if (*(int *)(param_1 + 0x74) == 1) {
    puVar5 = (undefined4 *)&DAT_806d050c;
    uVar3 = 0x28;
  }
  else {
    puVar5 = &DAT_806d064c;
    uVar3 = 0xd;
  }
  iVar1 = es9218_regmap_register_patch(*(undefined4 *)(param_1 + 0xc),puVar5,uVar3);
  if (-1 < iVar1) {
    *(undefined4 *)(param_1 + 0x10) = 1;
  }
  *(undefined4 *)(param_1 + 0x5c) = 1;
  return 0;
}

