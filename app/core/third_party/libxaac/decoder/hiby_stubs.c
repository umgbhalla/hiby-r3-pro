/* Written for this project, not part of libxaac. The MPEG Surround (mps), LD surround,
 * USAC and eSBR transposer sources are not copied: AAC-LC and HE-AAC never use them,
 * aac.c refuses every other object type, and leaving them out saves about 700 KB of
 * code and 3 MB of address space. These stand in for the symbols the rest of the
 * library still refers to. Any that is ever called reports a fatal error. */
#include <stdint.h>

#define STUB(name) int name(void); int name(void) { return (int)0x80000000u; }

STUB(ixheaacd_ac_spectral_data)
STUB(ixheaacd_dft_hbe_apply)
STUB(ixheaacd_dft_hbe_data_reinit)
STUB(ixheaacd_fac_decoding)
STUB(ixheaacd_fix2flt_data)
STUB(ixheaacd_fr_alias_cnx_fix)
STUB(ixheaacd_init_acelp_data)
STUB(ixheaacd_lpd_bpf_fix)
STUB(ixheaacd_lpd_channel_stream)
STUB(ixheaacd_lpd_dec)
STUB(ixheaacd_lpd_dec_update)
STUB(ixheaacd_qmf_hbe_apply)
STUB(ixheaacd_qmf_hbe_data_reinit)
STUB(ixheaacd_td_frm_dec)
STUB(ixheaacd_tw_buff_update)
STUB(ixheaacd_usac_apply_ec)
STUB(ixheaacd_usac_ec_init)

STUB(ixheaacd_aac_mps_init)
STUB(ixheaacd_heaac_mps_apply)
STUB(ixheaacd_ld_mps_apply)
STUB(ixheaacd_ld_mps_frame_parsing)
STUB(ixheaacd_ld_spatial_specific_config)
STUB(ixheaacd_mps_apply)
STUB(ixheaacd_mps_create)
STUB(ixheaacd_mps_frame_parsing)
STUB(ixheaacd_mps_synt_out_calc_dec)

/* called for every stream: nothing to reserve */
int ixheaacd_getsize_mps_persistent(void);
int ixheaacd_getsize_mps_persistent(void) { return 0; }
int ixheaacd_mps_persistent_buffer_sizes(void);
int ixheaacd_mps_persistent_buffer_sizes(void) { return 0; }
int ixheaacd_set_mps_persistent_buffers(void);
int ixheaacd_set_mps_persistent_buffers(void) { return 0; }
/* the first member of the state is the scratch pointer's owner; nothing reads it */
void ixheaacd_set_scratch_buffers(void *state, void *scratch);
void ixheaacd_set_scratch_buffers(void *state, void *scratch) { (void)state; (void)scratch; }

const int32_t ixheaacd_ldmps_polyphase_filter_coeff_fix[1280];
