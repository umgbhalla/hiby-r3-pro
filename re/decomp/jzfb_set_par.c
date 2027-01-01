// jzfb_set_par @ 8022e348


undefined4 jzfb_set_par(int param_1)

{
  int iVar1;
  uint uVar2;
  uint uVar3;
  uint *puVar4;
  undefined4 uVar5;
  code *pcVar6;
  int *piVar7;
  uint uVar8;
  uint uVar9;
  uint uVar10;
  int *piVar11;
  uint uVar12;
  int iVar13;
  int iVar14;
  int iVar15;
  int *local_50 [4];
  int local_40;
  uint local_3c;
  uint local_38;
  uint local_34;
  uint local_30;
  
  piVar11 = *(int **)(param_1 + 0x264);
  iVar13 = piVar11[0x17];
  iVar1 = jzfb_get_mode(param_1 + 0x44,param_1);
  if (iVar1 == 0) {
    dev_err(*(undefined4 *)(param_1 + 0x248),s__s_get_video_mode_failed_8063b9e0,
            s_jzfb_set_par_80599118);
    return 0xffffffea;
  }
  *(int *)(param_1 + 0x23c) = iVar1;
  uVar10 = *(int *)(iVar1 + 0x14) + *(int *)(iVar1 + 0x24) + *(int *)(iVar1 + 8) +
           *(int *)(iVar1 + 0x18) & 0xffff;
  uVar12 = *(int *)(iVar1 + 0x1c) + *(int *)(iVar1 + 0x28) + *(int *)(iVar1 + 0xc) +
           *(int *)(iVar1 + 0x20) & 0xffff;
  uVar2 = *(uint *)(iVar13 + 0xc);
  if ((*(uint *)(iVar1 + 0x2c) & 1) == 0) {
    local_30 = uVar2 | 0x12000800;
  }
  else {
    local_30 = uVar2 | 0x12000000;
  }
  if ((*(uint *)(iVar1 + 0x2c) & 2) == 0) {
    local_30 = local_30 | 0x100;
  }
  uVar8 = *(uint *)(iVar13 + 0x1c);
  if ((uVar8 & 2) != 0) {
    local_30 = local_30 | 0x400;
  }
  if ((uVar8 & 4) != 0) {
    local_30 = local_30 | 0x200;
  }
  iVar14 = -0x40000000;
  if ((uVar8 & 1) == 0) {
    iVar14 = 0x40000000;
  }
  local_3c = iVar14 + 0x2800;
  if (uVar2 == 0x8000000d) {
    uVar9 = *(uint *)(iVar13 + 0x20);
    uVar8 = *(uint *)(iVar13 + 0x30);
    uVar2 = uVar9 | 0x1400;
    if (uVar8 == 0x10) {
      uVar8 = 0x4000;
LAB_8022e508:
      uVar3 = *(uint *)(iVar13 + 0x24);
    }
    else {
      if (0x10 < uVar8) {
        if (uVar8 == 0x12) {
          uVar2 = uVar9 | 0x1600;
          uVar8 = 0x6000;
        }
        else {
          if (uVar8 != 0x18) goto LAB_8022e4e4;
          uVar2 = uVar9 | 0x1700;
          uVar8 = 0x8000;
        }
        goto LAB_8022e508;
      }
      if (uVar8 == 8) {
        uVar2 = uVar9 | 0x1500;
        uVar8 = 0;
        goto LAB_8022e508;
      }
      if (uVar8 != 9) {
LAB_8022e4e4:
        uVar8 = 0;
        local_34 = uVar10;
        printk(s_ERR__please_check_out_your_bus_w_8063c5a0);
        uVar10 = local_34;
        goto LAB_8022e508;
      }
      uVar8 = 0x2000;
      uVar3 = *(uint *)(iVar13 + 0x24);
    }
    if ((uVar3 & 1) != 0) {
      uVar2 = uVar2 | 2;
    }
    if ((uVar3 & 2) != 0) {
      uVar2 = uVar2 | 8;
    }
    if ((uVar3 & 4) != 0) {
      uVar2 = uVar2 | 0x10;
    }
    if ((uVar3 & 8) != 0) {
      uVar8 = uVar8 | 0x800;
    }
    if ((uVar3 & 0x60) == 0x60) {
      uVar8 = uVar8 | 6;
    }
    uVar9 = 0x134;
    if ((uVar3 & 0x80) != 0) {
      uVar8 = uVar8 | 0x400;
    }
  }
  else {
    uVar9 = 0;
    uVar2 = 0;
    uVar8 = 0;
  }
  if (*(uint *)(iVar1 + 0x10) == 0) {
    uVar3 = uVar12 * uVar10 * *(int *)(iVar1 + 4);
    if (*(int *)(iVar13 + 0xc) == 0xc) {
      uVar3 = uVar10 * *(int *)(iVar1 + 4) * (uVar12 + *(int *)(iVar1 + 8) * 2);
    }
    uVar10 = 1000000000 / (uVar3 / 1000);
    *(uint *)(iVar1 + 0x10) = uVar10;
    *(uint *)(param_1 + 0xa8) = uVar10;
  }
  else {
    uVar3 = (1000000000 / *(uint *)(iVar1 + 0x10)) * 1000;
    *(uint *)(iVar1 + 4) = (uVar3 / uVar12) / uVar10;
  }
  local_40 = *piVar11;
  jzfb_disable(param_1);
  mutex_lock(piVar11 + 0x43);
  *(uint *)(piVar11[0x18] + 0xc) = *(int *)(iVar1 + 8) << 0x10 | *(uint *)(iVar1 + 0xc);
  *(undefined4 *)(piVar11[0x18] + 0x10) = *(undefined4 *)(iVar1 + 8);
  *(undefined4 *)(piVar11[0x18] + 0x14) = *(undefined4 *)(iVar1 + 0xc);
  *(undefined4 *)(piVar11[0x18] + 8) = 0;
  *(undefined4 *)(piVar11[0x18] + 4) = 0;
  *(uint *)(piVar11[0x18] + 0xa0) = uVar2;
  *(uint *)(piVar11[0x18] + 0xa4) = uVar9;
  *(uint *)(piVar11[0x18] + 0xb8) = uVar8;
  *(undefined4 *)(piVar11[0x18] + 0xb0) = 0;
  *(undefined4 *)(piVar11[0x18] + 0xb4) = 0;
  *(uint *)piVar11[0x18] = local_30 | 0xf00000;
  *(uint *)(piVar11[0x18] + 0x30) = local_3c | *(uint *)(piVar11[0x18] + 0x30);
  *(undefined4 *)(piVar11[0x18] + 0x2c0) = 0xc7ff2100;
  iVar14 = *(int *)(param_1 + 0x23c);
  iVar1 = *(int *)(param_1 + 0x264);
  if (iVar14 == 0) {
    dev_err(*(undefined4 *)(iVar1 + 0x58),s__s__video_mode_is_NULL_8063baf8,
            s_jzfb_config_fg0_80599128);
  }
  else {
    *(undefined4 *)(iVar1 + 0x168) = 0;
    iVar15 = jzfb_get_controller_bpp(iVar1);
    uVar5 = 0x20;
    if (iVar15 != 0x20) {
      uVar5 = 0x10;
    }
    *(undefined4 *)(iVar1 + 0x16c) = uVar5;
    *(undefined4 *)(iVar1 + 0x174) = 0;
    *(undefined4 *)(iVar1 + 0x170) = 0;
    *(undefined4 *)(iVar1 + 0x178) = *(undefined4 *)(iVar14 + 8);
    *(undefined4 *)(iVar1 + 0x17c) = *(undefined4 *)(iVar14 + 0xc);
    uVar5 = 0xd5;
    if (*(int *)(iVar1 + 0x160) != 2) {
      uVar5 = 0x80;
    }
    *(undefined4 *)(*(int *)(iVar1 + 0x60) + 0x90) = uVar5;
  }
  iVar15 = *(int *)(param_1 + 0x264);
  puVar4 = (uint *)kmem_cache_alloc(DAT_807691fc,0xd0);
  local_50[0] = (int *)__kmalloc((*(int *)(iVar15 + 0x10) + -1) * 0x20,0xd0);
  iVar14 = *(int *)(iVar15 + 0x10);
  for (iVar1 = 1; iVar1 < iVar14 + -1; iVar1 = iVar1 + 1) {
    local_50[iVar1] = local_50[0] + iVar1 * 8;
  }
  iVar14 = *(int *)(param_1 + 0x23c);
  iVar1 = *(int *)(param_1 + 0x264);
  if (iVar14 == 0) {
    dev_err(*(undefined4 *)(iVar1 + 0x58),s__s__video_mode_is_NULL_8063baf8,
            s_jzfb_calculate_size_80599138);
    iVar1 = *(int *)(param_1 + 0x264);
  }
  else {
    if ((*(uint *)(iVar1 + 0x174) < *(uint *)(iVar14 + 0xc) &&
        *(uint *)(iVar1 + 0x170) < *(uint *)(iVar14 + 8)) &&
        *(int *)(iVar1 + 0x178) + *(uint *)(iVar1 + 0x170) <= *(uint *)(iVar14 + 8)) {
      if (*(uint *)(iVar1 + 0x174) + *(int *)(iVar1 + 0x17c) <= *(uint *)(iVar14 + 0xc)) {
        uVar10 = ((uint)(*(int *)(iVar1 + 0x178) * *(int *)(iVar1 + 0x16c)) >> 3) + 3 >> 2;
        *puVar4 = uVar10;
        puVar4[1] = uVar10 * *(int *)(iVar1 + 0x17c);
        uVar10 = (*(int *)(iVar14 + 8) + 3U & 0xfffffffc) * (*(uint *)(iVar1 + 0x16c) >> 3) >> 2;
        puVar4[2] = uVar10;
        *(uint *)(iVar1 + 0xc4) = uVar10 * *(int *)(iVar14 + 0xc) * 4;
        uVar10 = (*(int *)(iVar1 + 0x17c) + -1) * 0x1000 & 0xfff000;
        puVar4[3] = uVar10;
        puVar4[3] = uVar10 | *(int *)(iVar1 + 0x178) - 1U & 0xfff;
        iVar1 = *(int *)(param_1 + 0x264);
        goto LAB_8022e8c0;
      }
      uVar5 = *(undefined4 *)(param_1 + 0x248);
    }
    else {
      uVar5 = *(undefined4 *)(param_1 + 0x248);
    }
    _dev_info(uVar5,s_Invalid_foreground_size_or_posit_8063c5d0);
    iVar1 = *(int *)(param_1 + 0x264);
  }
LAB_8022e8c0:
  *local_50[0] = *(int *)(iVar1 + 0xe0) + 0x40;
  local_50[0][3] = 0x44000000;
  local_50[0][3] = puVar4[1] | 0x44000000;
  local_50[0][1] = *(int *)(iVar1 + 0x70);
  local_50[0][2] = 0xda0da0;
  if (*(int *)(*(int *)(iVar1 + 0xcc) + 0x18) < 0) {
    local_50[0][6] = -0x80000000;
  }
  else {
    local_50[0][6] = 0;
  }
  uVar2 = puVar4[2];
  uVar10 = *puVar4;
  local_50[0][4] = uVar2 - uVar10;
  if (uVar2 - uVar10 == 0) {
    local_50[0][5] = 0;
  }
  else {
    local_50[0][5] = *puVar4;
  }
  if (*(int *)(iVar1 + 0x16c) == 0x10) {
    uVar10 = 0x20000000;
LAB_8022e968:
    uVar10 = local_50[0][6] | uVar10;
  }
  else {
    if (*(int *)(iVar1 + 0x16c) != 0x1e) {
      uVar10 = 0x28000000;
      goto LAB_8022e968;
    }
    uVar10 = local_50[0][6] | 0x38000000;
  }
  local_50[0][6] = uVar10;
  uVar10 = local_50[0][6];
  local_50[0][6] = uVar10 | 0x5000000;
  uVar10 = (*(uint *)(iVar1 + 0x174) & 0xfff) << 0xc | uVar10 | 0x5000000;
  local_50[0][6] = uVar10;
  local_50[0][6] = uVar10 | *(uint *)(iVar1 + 0x170) & 0xfff;
  local_50[0][7] = -0x1000000;
  local_50[0][7] = puVar4[3] | 0xff000000;
  local_50[0][8] = *(int *)(iVar1 + 0xe0);
  local_50[0][0xb] = 0x24000000;
  local_50[0][9] = 0;
  local_50[0][0xe] = 0;
  local_50[0][0xf] = 0;
  local_50[0][10] = 0xda0da1;
  local_50[0][0xc] = 0;
  local_50[0][0xd] = 0;
  local_50[0][0x10] = *(int *)(iVar1 + 0xe0);
  iVar14 = *(int *)(iVar1 + 0x7c);
  local_50[0][0x12] = 0xda0da2;
  local_50[0][0x11] = iVar14;
  local_50[0][0x14] = 0;
  local_50[0][0x15] = 0;
  local_50[0][0x17] = 0;
  local_50[0][0x13] = *(uint *)(*(int *)(iVar1 + 0x5c) + 0x28) | 0x24000000;
  local_50[0][0x16] = *(int *)(*(int *)(iVar1 + 0x5c) + 0x28);
  iVar1 = iVar15;
  for (iVar14 = 0; iVar14 < *(int *)(iVar15 + 0x10) + -1; iVar14 = iVar14 + 1) {
    piVar7 = local_50[iVar14];
    **(int **)(iVar1 + 0xcc) = *piVar7;
    *(int *)(*(int *)(iVar1 + 0xcc) + 4) = piVar7[1];
    *(int *)(*(int *)(iVar1 + 0xcc) + 8) = piVar7[2];
    *(int *)(*(int *)(iVar1 + 0xcc) + 0xc) = piVar7[3];
    *(int *)(*(int *)(iVar1 + 0xcc) + 0x10) = piVar7[4];
    *(int *)(*(int *)(iVar1 + 0xcc) + 0x14) = piVar7[5];
    *(int *)(*(int *)(iVar1 + 0xcc) + 0x18) = piVar7[6];
    *(int *)(*(int *)(iVar1 + 0xcc) + 0x1c) = piVar7[7];
    iVar1 = iVar1 + 4;
  }
  if (*(int *)(*(int *)(iVar15 + 0x5c) + 0xc) == -0x7ffffff3) {
    iVar1 = *(int *)(iVar15 + 0xd4) + 0x60000000;
  }
  else {
    iVar1 = **(int **)(iVar15 + 0xcc);
  }
  *(int *)(*(int *)(iVar15 + 0x60) + 0x40) = iVar1;
  kzfree(local_50[0]);
  kzfree(puVar4);
  mutex_unlock(piVar11 + 0x43);
  iVar1 = clk_is_enabled(piVar11[0x67]);
  if (iVar1 == 0) {
    iVar1 = piVar11[0x67];
  }
  else {
    clk_disable(piVar11[0x67]);
    iVar1 = piVar11[0x67];
  }
  clk_set_rate(iVar1,1000000);
  clk_enable(piVar11[0x67]);
  if (piVar11[0x69] == 0) {
    dev_printk(&DAT_8061e1a4,piVar11[0x16],s_LCDC__PixClock__lu_8063c5f4,uVar3);
    iVar1 = piVar11[0x16];
    uVar5 = clk_get_rate(piVar11[0x67]);
    dev_printk(&DAT_8061e1a4,iVar1,s_LCDC__PixClock__lu_real__8063c608,uVar5);
  }
  if (*(int *)(iVar13 + 0xc) != -0x7ffffff3) goto LAB_8022ee7c;
  puVar4 = *(uint **)(param_1 + 0x264);
  uVar10 = puVar4[0x17];
  if (*(int *)(uVar10 + 0xc) == -0x7ffffff3) {
    local_3c = *puVar4;
    iVar1 = lcd_display_inited_by_uboot();
    if (iVar1 == 0) {
      jzfb_enable(param_1);
      pcVar6 = *(code **)(uVar10 + 0x44);
    }
    else {
      pcVar6 = *(code **)(uVar10 + 0x44);
    }
    if (pcVar6 != (code *)0x0) {
      (*pcVar6)();
    }
    iVar1 = lcd_display_inited_by_uboot();
    if (iVar1 == 0) {
      if (*(int *)(uVar10 + 0x38) == 0) {
        pcVar6 = *(code **)(uVar10 + 0x8c);
      }
      else {
        uVar2 = 0;
        if (*(int *)(uVar10 + 0x3c) != 0) {
LAB_8022ed58:
          uVar12 = *(uint *)(uVar10 + 0x38);
          do {
            if (uVar12 <= uVar2) {
              iVar1 = 10000;
              goto LAB_8022ed7c;
            }
            piVar7 = (int *)(*(int *)(uVar10 + 0x3c) + uVar2 * 8);
            iVar1 = *piVar7;
            if (iVar1 == 1) {
              local_38 = piVar7[1];
              uVar12 = 10000;
              uVar8 = 0xffffffff;
              while ((*(uint *)(puVar4[0x18] + 0xa8) & 1) != 0) {
                if (uVar12 - 1 == uVar8) {
                  dev_err(puVar4[0x16],s_SLCDC_wait_busy_state_wrong_8063c584);
                  uVar12 = puVar4[0x18];
                  goto LAB_8022ec9c;
                }
                local_34 = uVar12 - 1;
                local_30 = uVar8;
                __udelay(10);
                uVar12 = local_34;
                uVar8 = local_30;
              }
              uVar12 = puVar4[0x18];
LAB_8022ec9c:
              *(uint *)(uVar12 + 0xac) = local_38;
              pcVar6 = *(code **)(uVar10 + 0x88);
            }
            else if (iVar1 == 0) {
              local_38 = piVar7[1];
              uVar12 = 10000;
              uVar8 = 0xffffffff;
              while ((*(uint *)(puVar4[0x18] + 0xa8) & 1) != 0) {
                if (uVar12 - 1 == uVar8) {
                  dev_err(puVar4[0x16],s_SLCDC_wait_busy_state_wrong_8063c584);
                  break;
                }
                local_34 = uVar12 - 1;
                local_30 = uVar8;
                __udelay(10);
                uVar12 = local_34;
                uVar8 = local_30;
              }
              *(uint *)(puVar4[0x18] + 0xac) = local_38 | 0x40000000;
              pcVar6 = *(code **)(uVar10 + 0x88);
            }
            else if (iVar1 == 2) {
              __udelay(piVar7[1]);
              pcVar6 = *(code **)(uVar10 + 0x88);
            }
            else {
              dev_err(puVar4[0x16],s_Unknow_SLCD_data_type_8063c624);
              pcVar6 = *(code **)(uVar10 + 0x88);
            }
            uVar2 = uVar2 + 1;
            if (pcVar6 == (code *)0x0) goto LAB_8022ed58;
            (*pcVar6)();
            uVar12 = *(uint *)(uVar10 + 0x38);
          } while( true );
        }
        pcVar6 = *(code **)(uVar10 + 0x8c);
      }
      goto LAB_8022edac;
    }
    uVar2 = *(uint *)(uVar10 + 0x10);
    goto LAB_8022edc0;
  }
  uVar10 = *(uint *)(iVar13 + 0x24);
LAB_8022ee58:
  if ((uVar10 & 0x10) != 0) {
    *(uint *)(piVar11[0x18] + 0xb8) = *(uint *)(piVar11[0x18] + 0xb8) | 1;
  }
  *(uint *)(piVar11[0x18] + 0xa4) = uVar9 | 1;
LAB_8022ee7c:
  iVar1 = clk_is_enabled(piVar11[0x67]);
  if (iVar1 == 0) {
    iVar1 = piVar11[0x67];
  }
  else {
    clk_disable(piVar11[0x67]);
    iVar1 = piVar11[0x67];
  }
  clk_set_rate(iVar1,uVar3);
  clk_enable(piVar11[0x67]);
  if (local_40 != 0) {
    jzfb_enable(param_1);
  }
  return 0;
LAB_8022ed7c:
  if ((*(uint *)(puVar4[0x18] + 0xa8) & 1) == 0) goto code_r0x8022ed88;
  iVar1 = iVar1 + -1;
  if (iVar1 == -1) {
    dev_err(puVar4[0x16],s_SLCDC_wait_busy_state_wrong_8063c584);
    pcVar6 = *(code **)(uVar10 + 0x8c);
    goto LAB_8022edac;
  }
  __udelay(10);
  goto LAB_8022ed7c;
code_r0x8022ed88:
  pcVar6 = *(code **)(uVar10 + 0x8c);
LAB_8022edac:
  if (pcVar6 == (code *)0x0) {
    uVar2 = *(uint *)(uVar10 + 0x10);
  }
  else {
    (*pcVar6)();
    uVar2 = *(uint *)(uVar10 + 0x10);
  }
LAB_8022edc0:
  uVar2 = uVar2 / *(uint *)(uVar10 + 0x30);
  if (uVar2 != 1) {
    uVar12 = *(uint *)(puVar4[0x18] + 0xb8) & 0xffffe3ff;
    iVar1 = *(int *)(uVar10 + 0x34);
    if (iVar1 == 2) {
      uVar12 = uVar12 | 0x100;
    }
    else if (iVar1 == 3) {
      uVar12 = uVar12 | 0x200;
    }
    else {
      uVar10 = 0x100;
      if (iVar1 != 1) {
        if (uVar2 != 2) {
          uVar10 = 0x200;
        }
        uVar12 = uVar12 | uVar10;
      }
    }
    *(uint *)(puVar4[0x18] + 0xb8) = uVar12;
    dev_printk(&DAT_8061e1a4,puVar4[0x16],s_the_slcd_slcd_cfg_new_is__08x_8063c63c);
  }
  iVar1 = lcd_display_inited_by_uboot();
  if (iVar1 == 0) {
    if (local_3c != 0) {
      uVar10 = *(uint *)(iVar13 + 0x24);
      goto LAB_8022ee58;
    }
    jzfb_disable(param_1);
  }
  uVar10 = *(uint *)(iVar13 + 0x24);
  goto LAB_8022ee58;
}

