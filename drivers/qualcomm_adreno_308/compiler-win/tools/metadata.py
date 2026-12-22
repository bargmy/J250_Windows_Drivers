"""ABI1 metadata reader shared by independent host/ARM verification.
SPDX-License-Identifier: MIT
"""
import struct
PREFIX='bytes stage instruction_groups full_registers half_registers constants samplers varying_components input_components instruction_dwords instruction_count flags branch_depth loop_count private_bytes subgroup_size hardware_thread_quads inputs_count outputs_count varying_count fragcoord_component_mask'.split()
PAYLOAD_WORDS=2545
ARM_RESULT_BYTES=16+PAYLOAD_WORDS*4
def decode(data):
    if len(data)!=8+PAYLOAD_WORDS*4:raise ValueError(f'Invalid metadata length {len(data)}')
    words=list(struct.unpack('<'+str(len(data)//4)+'I',data));index=0;result={}
    def take(n):
        nonlocal index
        out=words[index:index+n];index+=n;return out
    result['abi_version'],result['chip_id']=take(2)
    result.update(zip(PREFIX,take(len(PREFIX))))
    result['inputs']=[dict(zip(['slot','regid','compmask','inloc','flags'],take(5))) for _ in range(34)]
    result['outputs']=[dict(zip(['slot','regid','view','half'],take(4))) for _ in range(34)]
    result['position_regid'],result['psize_regid']=take(2)
    result['color_regid']=take(8);result['depth_regid']=take(1)[0]
    result['barycentric_regid']=take(7)
    result['coord_regid'],result['face_regid']=take(2)
    result['num_ubos'],result['num_app_ubos'],result['num_driver_params']=take(3)
    result['constant_data_offset'],result['constant_data_bytes']=take(2)
    result['ubo_const_offset'],result['driver_const_offset'],result['immediate_const_offset']=take(3)
    result['primitive_map_const_offset'],result['primitive_param_const_offset']=take(2)
    result['immediate_words']=take(1)[0];result['immediates']=take(2048)
    result['push_range_count'],result['push_bytes']=take(2)
    result['push_ranges']=[take(4) for _ in range(32)]
    result['driver_ubos']=[take(2) for _ in range(4)]
    result['pipeline_ready']=take(1)[0]
    assert index==len(words)
    assert result['abi_version']==1 and result['chip_id']==0x03000620
    assert result['inputs_count']<=34 and result['outputs_count']<=34
    assert result['push_range_count']<=32 and result['immediate_words']<=2048
    assert result['pipeline_ready'] in (0, 1)
    result['inputs']=result['inputs'][:result['inputs_count']]
    result['outputs']=result['outputs'][:result['outputs_count']]
    result['immediates']=result['immediates'][:result['immediate_words']]
    result['push_ranges']=result['push_ranges'][:result['push_range_count']]
    return result
