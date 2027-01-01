// jzfb_ioctl @ 8022fb18


undefined4 jzfb_ioctl(int param_1,uint param_2,uint param_3)

{
  int iVar1;
  uint uVar2;
  int iVar3;
  undefined4 uVar4;
  char *pcVar5;
  int *piVar6;
  uint *puVar7;
  int unaff_gp;
  undefined1 auStack_40 [36];
  uint local_1c [2];
  
  piVar6 = *(int **)(param_1 + 0x264);
  puVar7 = (uint *)piVar6[0x17];
  if (param_2 == 0x80044650) {
    memset(auStack_40,0,0x24);
    if ((code *)puVar7[0x18] == (code *)0x0) {
      return 0xe;
    }
    (*(code *)puVar7[0x18])(auStack_40);
    if (((param_3 + 0x24 | param_3) & *(uint *)(unaff_gp + 0x18)) == 0) {
      iVar1 = 0x24;
      uVar4 = __copy_user(param_3,auStack_40);
      if (iVar1 == 0) {
        return uVar4;
      }
    }
    return 0xe;
  }
  if (param_2 < 0x80044651) {
    if (param_2 != 0x80044620) {
      if (param_2 < 0x80044621) {
        if (param_2 == 0x40044700) {
          if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) == 0) {
            __copy_user(param_3,puVar7,4);
            return 0;
          }
          return 0;
        }
        if (param_2 != 0x40044701) {
          return 0;
        }
        iVar1 = __kmalloc(*puVar7 << 2,0x80d0);
        uVar2 = 0;
        while (uVar2 < *puVar7) {
          iVar3 = *(int *)(uVar2 * 0x38 + puVar7[1] + 0x34);
          if (iVar3 == 0) {
            uVar2 = uVar2 + 1;
          }
          else {
            *(int *)(iVar1 + uVar2 * 4) = iVar3;
            uVar2 = uVar2 + 1;
          }
        }
        uVar2 = *puVar7 * 4;
        if (((uVar2 | param_3 | uVar2 + param_3) & *(uint *)(unaff_gp + 0x18)) == 0) {
          iVar1 = __copy_user(param_3,iVar1);
        }
        kzfree(iVar1);
        return 0;
      }
      if (param_2 == 0x80044630) {
        while( true ) {
          if (*piVar6 == 0) {
            return 0;
          }
          if ((*(uint *)(piVar6[0x18] + 0xa8) & 1) == 0) break;
          __udelay(1);
        }
        return 0;
      }
      if (param_2 != 0x80044640) {
        return 0;
      }
      if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) == 0) {
        iVar1 = 4;
        __copy_user(local_1c,param_3);
        if (iVar1 == 0) {
          if (local_1c[0] == 0) {
            DAT_807785f4 = 0;
            return 0;
          }
          DAT_807785f4 = 1;
          return 0;
        }
      }
      printk(s_switch_buf_err_8063c8f4);
      return 0xfffffff2;
    }
    if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) != 0) {
      return 0xfffffff2;
    }
    iVar1 = 4;
    __copy_user(local_1c,param_3);
    if (iVar1 != 0) {
      return 0xfffffff2;
    }
    if (local_1c[0] == 0) {
      mutex_lock(piVar6 + 0x51);
      if (piVar6[0x69] != 0) {
        jzfb_resume();
        piVar6[0x69] = 0;
      }
    }
    else {
      mutex_lock(piVar6 + 0x51);
      if (piVar6[0x69] == 0) {
        jzfb_suspend();
        piVar6[0x69] = 1;
      }
    }
LAB_80230090:
    mutex_unlock(piVar6 + 0x51);
    return 0;
  }
  if (param_2 == 0x80044702) {
    if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) != 0) {
      return 0xfffffff2;
    }
    iVar1 = 4;
    __copy_user(piVar6 + 0x1c,param_3);
  }
  else {
    if (0x80044702 < param_2) {
      if (param_2 == 0x80044703) {
        if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) != 0) {
          return 0xfffffff2;
        }
        iVar1 = 4;
        uVar2 = __copy_user(local_1c,param_3);
        if (iVar1 != 0) {
          return 0xfffffff2;
        }
        for (; uVar2 != *puVar7; uVar2 = uVar2 + 1) {
          iVar1 = uVar2 * 0x38 + puVar7[1];
          if (*(uint *)(iVar1 + 0x34) == local_1c[0]) {
            jzfb_videomode_to_var(param_1 + 0x44,iVar1,*(undefined4 *)(piVar6[0x17] + 0xc));
            uVar4 = jzfb_set_par(param_1);
            return uVar4;
          }
        }
        uVar4 = *(undefined4 *)(param_1 + 0x248);
        pcVar5 = s_Not_find_equal_video_mode_at_pda_8063c8b0;
      }
      else {
        if (param_2 != 0x80044704) {
          return 0;
        }
        if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) == 0) {
          iVar1 = 4;
          __copy_user(local_1c,param_3);
          if (iVar1 == 0) {
            if (local_1c[0] == 0) {
              jzfb_disable(param_1);
              return 0;
            }
            jzfb_enable();
            return 0;
          }
        }
        uVar4 = *(undefined4 *)(param_1 + 0x248);
        pcVar5 = s_copy_FB_enable_value_failed_8063c8d4;
      }
      _dev_info(uVar4,pcVar5);
      return 0xfffffff2;
    }
    if (param_2 != 0x80044660) {
      if (param_2 != 0x80044661) {
        return 0;
      }
      iVar1 = piVar6[0x69];
      mutex_lock(piVar6 + 0x51);
      uVar2 = DAT_807785b0;
      if (DAT_807785b0 < 2) {
        (&DAT_8077859c)[DAT_807785b0 + 2] = 2;
        DAT_807785b4 = uVar2;
      }
      if (iVar1 == 0) {
        DAT_80778594 = DAT_80778594 + 1;
      }
      goto LAB_80230090;
    }
    iVar1 = piVar6[0x69];
    mutex_lock(piVar6 + 0x51);
    if (iVar1 == 0) {
      local_1c[0] = 0;
      while( true ) {
        if (1 < (int)local_1c[0]) {
          msleep(2);
          local_1c[0] = 0;
        }
        if ((&DAT_8077859c)[local_1c[0] + 2] == 0) break;
        local_1c[0] = local_1c[0] + 1;
      }
    }
    else if ((int)DAT_807785b4 < 0) {
      local_1c[0] = 0;
    }
    else {
      local_1c[0] = DAT_807785b4;
      if (1 < (int)DAT_807785b4) {
        local_1c[0] = 0;
      }
    }
    DAT_807785b0 = local_1c[0];
    if (local_1c[0] < 2) {
      (&DAT_8077859c)[local_1c[0] + 2] = 1;
    }
    mutex_unlock(piVar6 + 0x51);
    if (((param_3 + 4 | param_3) & *(uint *)(unaff_gp + 0x18)) != 0) {
      return 0xfffffff2;
    }
    iVar1 = 4;
    __copy_user(param_3,local_1c);
  }
  if (iVar1 == 0) {
    return 0;
  }
  return 0xfffffff2;
}

