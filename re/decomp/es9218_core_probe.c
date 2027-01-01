// es9218_core_probe @ 80404560


uint es9218_core_probe(int param_1)

{
  int iVar1;
  int *piVar2;
  uint uVar3;
  int iVar4;
  undefined1 *puVar5;
  uint *puVar6;
  
  DAT_80780fe0 = (int *)0x0;
  DAT_806d0504 = 0x13;
  iVar1 = gpio_request(0x13,s_r3pro_dac_choice_80613258);
  if (iVar1 == 0) {
    gpio_direction_input(DAT_806d0504);
    iVar1 = __gpio_get_value(DAT_806d0504);
    DAT_806d0508 = (uint)(iVar1 != 0);
    gpio_free(DAT_806d0504);
    if (DAT_806d0508 == 1) {
      printk(s_es9218_i2c_dac_probe_error_the_d_80679344);
      return 0xffffffea;
    }
  }
  else {
    gpio_free(DAT_806d0504);
    printk(s_err_r3pro_dac_choice_by_io_8061326c);
  }
  iVar1 = param_1 + 0x20;
  piVar2 = (int *)devm_kzalloc(iVar1,0x78,0xd0);
  if (piVar2 == (int *)0x0) {
    uVar3 = 0xfffffff4;
  }
  else {
    if (piVar2[0x1d] == 1) {
      puVar5 = (undefined1 *)0x806d048c;
    }
    else {
      puVar5 = &LAB_806d0414;
    }
    dev_set_drvdata(iVar1,piVar2);
    *piVar2 = param_1;
    uVar3 = devm_regmap_init_i2c(param_1,puVar5);
    piVar2[3] = uVar3;
    if (uVar3 < 0xfffff001) {
      piVar2[5] = 0;
      piVar2[0x1c] = 0;
      puVar6 = *(uint **)(param_1 + 0x78);
      if (puVar6 == (uint *)0x0) {
        uVar3 = 0xffffffea;
      }
      else {
        piVar2[0x12] = -1;
        piVar2[0x13] = -1;
        uVar3 = puVar6[3];
        piVar2[0x16] = 0;
        piVar2[0x15] = uVar3;
        piVar2[0x18] = (uint)(puVar6[8] == 1);
        if (0 < (int)puVar6[6]) {
          piVar2[1] = puVar6[6];
        }
        if (*puVar6 < 0x100) {
          uVar3 = devm_gpio_request(iVar1,*puVar6,s_es9218_reset_80679374);
          if (uVar3 != 0) {
            return uVar3;
          }
          uVar3 = *puVar6;
          piVar2[0x12] = uVar3;
          gpio_direction_output(uVar3,0);
          iVar4 = piVar2[0x15];
        }
        else {
          iVar4 = piVar2[0x15];
        }
        if (iVar4 == 1) {
          piVar2[0x16] = puVar6[4];
          if (0 < (int)puVar6[7]) {
            piVar2[2] = puVar6[7];
          }
          if (puVar6[1] < 0x100) {
            uVar3 = devm_gpio_request(iVar1,puVar6[1],s_es9218_bal_reset_80679384);
            if (uVar3 != 0) {
              return uVar3;
            }
            uVar3 = puVar6[1];
            piVar2[0x13] = uVar3;
            gpio_direction_output(uVar3,0);
            uVar3 = puVar6[2];
          }
          else {
            uVar3 = puVar6[2];
          }
          if (uVar3 < 0x100) {
            uVar3 = devm_gpio_request(iVar1,uVar3,s_es9218_channel_sel_80679398);
            if (uVar3 != 0) {
              return uVar3;
            }
            uVar3 = puVar6[2];
            piVar2[0x14] = uVar3;
            gpio_direction_output(uVar3,0);
            uVar3 = puVar6[5];
          }
          else {
            uVar3 = puVar6[5];
          }
        }
        else {
          piVar2[0x13] = 0;
          piVar2[0x14] = 0;
          piVar2[0x15] = 0;
          piVar2[2] = 0;
          piVar2[0x16] = 0;
          uVar3 = puVar6[5];
        }
        piVar2[0x19] = (uint)(uVar3 != 0);
        piVar2[6] = (int)s_es9218_avdd_80613358;
        piVar2[9] = (int)s_es9218_vcca_80613364;
        piVar2[0xc] = (int)&DAT_80613370;
        piVar2[0xf] = (int)s_es9218_avcc18_80613380;
        uVar3 = devm_regulator_bulk_get(iVar1,4,piVar2 + 6);
        if ((uVar3 == 0) && (uVar3 = sysfs_create_group(param_1 + 0x28,&DAT_805b7e50), uVar3 == 0))
        {
          __mutex_init(&DAT_80780fe4,s__es9218_mutex_806793ac,&DAT_80730000);
          DAT_80780fe0 = piVar2;
        }
      }
    }
  }
  return uVar3;
}

