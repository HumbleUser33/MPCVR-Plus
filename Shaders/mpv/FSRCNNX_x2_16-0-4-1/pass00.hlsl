// Copyright (C) 2017-2021 igv
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU Lesser General Public
// License as published by the Free Software Foundation; either
// version 3.0 of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Lesser General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public
// License along with this program.  If not, see <https://www.gnu.org/licenses/>.
//
// Pass 0 of FSRCNNX_x2_16-0-4-1.glsl (feature map 1 + feature map 2 + feature map 3 + feature map 4), translated to HLSL by Shaders/mpv/mpv_shaders.py
// (glslang, then SPIRV-Cross), 4 of its passes as one, a target each: do not edit.

cbuffer MpvGlobals : register(b0)
{
    float4 _46_pl_out_size : packoffset(c0);
    float4 _46_pl_input_target : packoffset(c1);
    float4 _46_pl_misc : packoffset(c2);
    float4 _46_pl_tex_size[8] : packoffset(c3);
    float4 _46_pl_tex_shift[8] : packoffset(c11);
    float4 _46_pl_params[8] : packoffset(c19);
};

Texture2D<float4> LUMA_raw : register(t1);
SamplerState _LUMA_raw_sampler : register(s1);

static float2 pl_pos;
static float4 pl_out0;
static float4 pl_out1;
static float4 pl_out2;
static float4 pl_out3;

struct SPIRV_Cross_Input
{
    float2 pl_pos : TEXCOORD0;
};

struct SPIRV_Cross_Output
{
    float4 pl_out0 : SV_Target0;
    float4 pl_out1 : SV_Target1;
    float4 pl_out2 : SV_Target2;
    float4 pl_out3 : SV_Target3;
};

float4 hook0()
{
    float4 res = float4(-0.015858300030231475830078125f, 0.0481607876718044281005859375f, 0.02167440019547939300537109375f, 0.03275175392627716064453125f);
    res += (float4(0.0055716447532176971435546875f, -0.0011689565144479274749755859375f, 0.006035462953150272369384765625f, -0.00381429842673242092132568359375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-2.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(-0.0511216484010219573974609375f, 0.0695900619029998779296875f, -0.0402262769639492034912109375f, -0.26999187469482421875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0568219460546970367431640625f, 0.014323373325169086456298828125f, 0.0573288090527057647705078125f, 0.13294033706188201904296875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.074902988970279693603515625f, -0.0856373012065887451171875f, 0.02754732780158519744873046875f, 0.087011717259883880615234375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.005916827358305454254150390625f, 0.0431331694126129150390625f, 0.011086135171353816986083984375f, -0.0060971858911216259002685546875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0023135771043598651885986328125f, -0.03565101325511932373046875f, -0.0198473632335662841796875f, 0.15186250209808349609375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0796200335025787353515625f, -0.03324306011199951171875f, 0.16618941724300384521484375f, 0.0414402447640895843505859375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-1.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(0.391343593597412109375f, -0.0070745791308581829071044921875f, -0.3234040439128875732421875f, -0.3177863061428070068359375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.2875826358795166015625f, -0.15289388597011566162109375f, -0.0496717989444732666015625f, -0.084753356873989105224609375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.011888044886291027069091796875f, -0.0508498139679431915283203125f, -0.00215163105167448520660400390625f, 0.103234626352787017822265625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.07032288610935211181640625f, -0.16511420905590057373046875f, -0.119941771030426025390625f, -0.02882885001599788665771484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.125776767730712890625f, -0.10481382906436920166015625f, 0.4004893004894256591796875f, -0.0309179127216339111328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.791757524013519287109375f, 0.3903119266033172607421875f, 0.312605917453765869140625f, -0.00347884348593652248382568359375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 0.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(0.20192600786685943603515625f, 0.12871785461902618408203125f, -0.609987795352935791015625f, 0.22168605029582977294921875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0255547054111957550048828125f, 0.273510873317718505859375f, 0.13986460864543914794921875f, -0.077327989041805267333984375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.032799623906612396240234375f, 0.039329610764980316162109375f, -0.011884413659572601318359375f, -0.078830718994140625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0523803792893886566162109375f, 0.26357567310333251953125f, -0.084348388016223907470703125f, 0.2639326751232147216796875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.4495396912097930908203125f, -0.581383407115936279296875f, 0.15500764548778533935546875f, -0.101412333548069000244140625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.027533419430255889892578125f, 0.07606099545955657958984375f, -0.072881124913692474365234375f, -0.032372273504734039306640625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 1.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(-0.03022874332964420318603515625f, -0.06092645227909088134765625f, 0.02013333328068256378173828125f, -0.02185202203691005706787109375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.007870920933783054351806640625f, -0.0724855363368988037109375f, 0.01604898087680339813232421875f, -0.051989533007144927978515625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.009369975887238979339599609375f, -0.02211819775402545928955078125f, 0.001272144843824207782745361328125f, -0.1051536500453948974609375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.111847825348377227783203125f, 0.065017409622669219970703125f, -0.0050289300270378589630126953125f, 0.1248002946376800537109375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.01070285402238368988037109375f, -0.09386523067951202392578125f, 0.01554690487682819366455078125f, 0.0065242056734859943389892578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0103917606174945831298828125f, -0.0048142350278794765472412109375f, -0.006381266750395298004150390625f, 0.005858373828232288360595703125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 2.0f.xx), 0.0f) * 1.0f).x);
    return res;
}

float4 hook1()
{
    float4 res = float4(0.003512640483677387237548828125f, -0.1424804031848907470703125f, 0.009801924228668212890625f, -0.23243476450443267822265625f);
    res += (float4(-0.00815995596349239349365234375f, 0.01534012146294116973876953125f, -8.8481981947552412748336791992188e-05f, -0.0041208495385944843292236328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-2.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(0.0348629020154476165771484375f, -0.02610845305025577545166015625f, 0.14123819768428802490234375f, 0.012064841575920581817626953125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.01822018064558506011962890625f, 0.0420538075268268585205078125f, 0.12791036069393157958984375f, 0.0005762653308920562267303466796875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.007424036972224712371826171875f, 0.0205862484872341156005859375f, -0.02487925626337528228759765625f, -0.009688339196145534515380859375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.014757598750293254852294921875f, -0.013880114071071147918701171875f, 0.0336018688976764678955078125f, 0.010141917504370212554931640625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.016830019652843475341796875f, -0.0323963575065135955810546875f, -0.110362827777862548828125f, 0.0184982456266880035400390625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.033625803887844085693359375f, 0.00904605351388454437255859375f, 0.1413228511810302734375f, 0.02139510214328765869140625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-1.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(-0.21929858624935150146484375f, -0.121087558567523956298828125f, -0.59162580966949462890625f, 0.14279098808765411376953125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0442710407078266143798828125f, -0.0331254564225673675537109375f, 0.24504663050174713134765625f, 0.0069104693830013275146484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.038544900715351104736328125f, -0.01560254581272602081298828125f, 0.013066531158983707427978515625f, 0.0061669168062508106231689453125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.016250722110271453857421875f, 0.101315729320049285888671875f, 0.1922776401042938232421875f, -0.02959075011312961578369140625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.41034615039825439453125f, -0.26874828338623046875f, 0.28031957149505615234375f, 0.23680321872234344482421875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.059454299509525299072265625f, 1.11061084270477294921875f, -0.0012417822144925594329833984375f, 0.6573531627655029296875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 0.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(-0.32314503192901611328125f, -0.08182166516780853271484375f, -0.078077264130115509033203125f, 0.0890857279300689697265625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0311414338648319244384765625f, 0.011479658074676990509033203125f, -0.033379755914211273193359375f, 0.02200090698897838592529296875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.000567852635867893695831298828125f, -0.010871519334614276885986328125f, -0.14756558835506439208984375f, 0.012469197623431682586669921875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.08596648275852203369140625f, -0.00963619910180568695068359375f, -0.282512009143829345703125f, 0.038032911717891693115234375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.02968977950513362884521484375f, -0.330385386943817138671875f, 0.0030247638933360576629638671875f, 0.192808926105499267578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.106448478996753692626953125f, -0.08958099782466888427734375f, 0.19888101518154144287109375f, 0.07612590491771697998046875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 1.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(-0.011481807567179203033447265625f, 0.01295008324086666107177734375f, -0.084782682359218597412109375f, -0.01884375698864459991455078125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0039359503425657749176025390625f, -0.0073066619224846363067626953125f, 0.031617276370525360107421875f, 0.0056592230685055255889892578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.014325539581477642059326171875f, -0.00378818926401436328887939453125f, -0.1154748499393463134765625f, -0.009480874054133892059326171875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0334111787378787994384765625f, 0.0511705093085765838623046875f, 0.10905611515045166015625f, 0.0004155720234848558902740478515625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.01737861894071102142333984375f, -0.01892531104385852813720703125f, -0.09711380302906036376953125f, -0.0048367069102823734283447265625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.00205643265508115291595458984375f, -0.008842992596328258514404296875f, 0.0409048907458782196044921875f, 0.009855412878096103668212890625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 2.0f.xx), 0.0f) * 1.0f).x);
    return res;
}

float4 hook2()
{
    float4 res = float4(-0.0074675981886684894561767578125f, -0.011272774077951908111572265625f, -0.007815017364919185638427734375f, 0.0054601472802460193634033203125f);
    res += (float4(0.0058205719105899333953857421875f, 0.010442492552101612091064453125f, 0.01022494770586490631103515625f, -0.0246734209358692169189453125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-2.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(-0.0504507981240749359130859375f, -0.026587195694446563720703125f, -0.02115751802921295166015625f, 0.063991092145442962646484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.08543704450130462646484375f, 0.0320916883647441864013671875f, -0.0444113314151763916015625f, 0.066708080470561981201171875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.071748532354831695556640625f, 0.10076034069061279296875f, 0.0549219138920307159423828125f, 0.0006571425474248826503753662109375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.009647555649280548095703125f, -0.01095334626734256744384765625f, -0.00342939072288572788238525390625f, -0.029865682125091552734375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.06123958528041839599609375f, 0.14387394487857818603515625f, -0.1342615187168121337890625f, 0.00051356083713471889495849609375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.190510928630828857421875f, -0.04875795543193817138671875f, 0.121500037610530853271484375f, -0.3903875648975372314453125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-1.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(-0.110576651990413665771484375f, 0.1457407474517822265625f, 0.3190293610095977783203125f, 0.364491522312164306640625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.24068462848663330078125f, -0.100692324340343475341796875f, -0.20598156750202178955078125f, -0.0087168551981449127197265625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.02422956191003322601318359375f, 0.097342289984226226806640625f, 0.0189558453857898712158203125f, 0.04547567665576934814453125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.2777403295040130615234375f, -0.0261268876492977142333984375f, 0.055746294558048248291015625f, 0.11563880741596221923828125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.45936667919158935546875f, -0.574608743190765380859375f, 0.351687967777252197265625f, 0.544148743152618408203125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.1454727351665496826171875f, 0.4347074031829833984375f, -0.564951360225677490234375f, -0.2891949117183685302734375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 0.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(-0.19713576138019561767578125f, -0.05287013947963714599609375f, 0.12341810762882232666015625f, -0.31387150287628173828125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0748024880886077880859375f, -0.1438121795654296875f, -0.084964908659458160400390625f, -0.00266389339230954647064208984375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.13653361797332763671875f, 0.17828123271465301513671875f, 0.01451558060944080352783203125f, -0.0544562637805938720703125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.16096590459346771240234375f, 0.0399771369993686676025390625f, -0.24712042510509490966796875f, -0.3522113263607025146484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.001560823176987469196319580078125f, -0.30231380462646484375f, -0.057903222739696502685546875f, 0.0277623422443866729736328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0035330341197550296783447265625f, 0.22252224385738372802734375f, 0.25198352336883544921875f, 0.23585736751556396484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 1.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(0.07970096170902252197265625f, -0.13690672814846038818359375f, -0.003201167099177837371826171875f, -0.107875756919384002685546875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0340625829994678497314453125f, -0.0491722412407398223876953125f, 0.024866707623004913330078125f, 0.0046607558615505695343017578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.11011739075183868408203125f, 0.02553499303758144378662109375f, -0.012416091747581958770751953125f, 0.09409673511981964111328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.12850101292133331298828125f, 0.012611827813088893890380859375f, 0.108074463903903961181640625f, 0.0213258527219295501708984375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.03798313438892364501953125f, 0.1150698363780975341796875f, -0.0470580570399761199951171875f, -0.02745346911251544952392578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0675948560237884521484375f, -0.01508153043687343597412109375f, -0.0260353796184062957763671875f, 0.0053928769193589687347412109375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 2.0f.xx), 0.0f) * 1.0f).x);
    return res;
}

float4 hook3()
{
    float4 res = float4(0.02314048074185848236083984375f, 0.02640003152191638946533203125f, -0.01967823691666126251220703125f, 0.0193342305719852447509765625f);
    res += (float4(-0.00028649662272073328495025634765625f, -0.0063192103989422321319580078125f, 0.0176236815750598907470703125f, 0.002102254889905452728271484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-2.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(0.00303832185454666614532470703125f, 0.01605870388448238372802734375f, -0.02152965404093265533447265625f, 0.00225353171117603778839111328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.03272382915019989013671875f, 0.12944729626178741455078125f, 0.00041413636063225567340850830078125f, -0.064363025128841400146484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.007291853427886962890625f, 0.008103462867438793182373046875f, -0.0076351291500031948089599609375f, 0.061272569000720977783203125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.007739868946373462677001953125f, 0.0009626992978155612945556640625f, 0.0004907781840302050113677978515625f, 0.01583064533770084381103515625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-2.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0169805102050304412841796875f, 0.001700696535408496856689453125f, -0.0351677052676677703857421875f, 0.007060184143483638763427734375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0503231473267078399658203125f, -0.13598120212554931640625f, -0.17264021933078765869140625f, 0.050571002066135406494140625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * (-1.0f).xx), 0.0f) * 1.0f).x);
    res += (float4(0.5929844379425048828125f, -0.4670899212360382080078125f, 0.133879959583282470703125f, 0.0521798394620418548583984375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.00168578536249697208404541015625f, -0.098029173910617828369140625f, -0.076654501259326934814453125f, -0.1788613498210906982421875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0055230301804840564727783203125f, 0.02272762544453144073486328125f, 0.006213297136127948760986328125f, -0.02053142525255680084228515625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(-1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.063293226063251495361328125f, 0.02061242423951625823974609375f, 0.02031908929347991943359375f, -0.03830106556415557861328125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.3401337563991546630859375f, 0.034741647541522979736328125f, -0.12850470840930938720703125f, 0.18994639813899993896484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.4421386420726776123046875f, 0.2934384047985076904296875f, 0.84033310413360595703125f, -0.17306150496006011962890625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 0.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(-0.16779029369354248046875f, -0.22890651226043701171875f, -0.087660066783428192138671875f, 0.3486402034759521484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.0101460181176662445068359375f, -0.001374194049276411533355712890625f, -0.02273080311715602874755859375f, -0.12366686761379241943359375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(0.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.04161961376667022705078125f, -0.0025786985643208026885986328125f, -0.0321756042540073394775390625f, -0.0049003348685801029205322265625f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.02647559903562068939208984375f, 0.03660331666469573974609375f, -0.22300650179386138916015625f, -0.232204377651214599609375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.3769855499267578125f, 0.3444519937038421630859375f, -0.09135504066944122314453125f, 0.0529095120728015899658203125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.049657367169857025146484375f, 0.17348520457744598388671875f, -0.1757829487323760986328125f, -0.075400076806545257568359375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 1.0f.xx), 0.0f) * 1.0f).x);
    res += (float4(0.009239056147634983062744140625f, 0.0240796990692615509033203125f, 0.04865752160549163818359375f, 0.003469823859632015228271484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(1.0f, 2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.006107576191425323486328125f, 0.01638635434210300445556640625f, 0.0051472936756908893585205078125f, 0.02459781058132648468017578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -2.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0219590999186038970947265625f, -0.0549665205180644989013671875f, 0.0169540457427501678466796875f, 0.077354319393634796142578125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, -1.0f)), 0.0f) * 1.0f).x);
    res += (float4(0.013064012862741947174072265625f, -0.090699397027492523193359375f, 0.0318272411823272705078125f, 0.02135597728192806243896484375f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 0.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.02630355022847652435302734375f, -0.068315871059894561767578125f, 0.0060625332407653331756591796875f, -0.036672540009021759033203125f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * float2(2.0f, 1.0f)), 0.0f) * 1.0f).x);
    res += (float4(-0.0033458373509347438812255859375f, 0.01667169295251369476318359375f, -0.00669494457542896270751953125f, 0.00693772546947002410888671875f) * (LUMA_raw.SampleLevel(_LUMA_raw_sampler, (pl_pos + _46_pl_tex_shift[0].xy) + (_46_pl_tex_size[0].zw * 2.0f.xx), 0.0f) * 1.0f).x);
    return res;
}

void frag_main()
{
    pl_out0 = hook0();
    pl_out1 = hook1();
    pl_out2 = hook2();
    pl_out3 = hook3();
}

SPIRV_Cross_Output main(SPIRV_Cross_Input stage_input)
{
    pl_pos = stage_input.pl_pos;
    frag_main();
    SPIRV_Cross_Output stage_output;
    stage_output.pl_out0 = pl_out0;
    stage_output.pl_out1 = pl_out1;
    stage_output.pl_out2 = pl_out2;
    stage_output.pl_out3 = pl_out3;
    return stage_output;
}
