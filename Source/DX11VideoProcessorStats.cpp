/*
 * (C) 2026 see Authors.txt
 *
 * This file is part of MPC-BE.
 *
 * MPC-BE is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * MPC-BE is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

// CDX11VideoProcessor: the statistics, laid out as the pipeline with each step's GPU time.
// All of it is this fork's, and kept out of DX11VideoProcessor.cpp so that a merge of
// upstream's file meets as little of ours as possible (MERGING-UPSTREAM.md).

#include "stdafx.h"
#include "Helper.h"
#include "Times.h"
#include "resource.h"
#include "VideoRenderer.h"
#include "DX11VideoProcessor.h"
#include "DX11VideoProcessorShared.h"
#include "FrameGen/ScreenRate.h"
#include "Shaders.h"

// The statistics follow a picture: what comes in, each step it goes through in the
// order Process() takes them, with what each step costs on its own line, and then how
// it reaches the screen. The costs used to sit in lines of their own at the bottom,
// grouped by where their code came from -- DLSS SR's under "DLSS", FSRCNNX's under
// "Prescale" -- and a step was described in one place and timed in another.
std::wstring CDX11VideoProcessor::GetStatsText()
{
	// A label, then the text, then the time in a column of its own, right-aligned to
	// the end of the rules that head the blocks. Wide enough for the usual steps to keep
	// to one line ("D3D11 VP to R10G10B10A2_UNORM, converts chroma, resizes"), and well
	// under kStatsMaxColumns.
	constexpr size_t kLabel = 14;
	constexpr size_t kTimeEnd = 80;
	constexpr size_t kTime = 6;

	std::wstring str;
	str.reserve(1600);
	str.assign(m_strStatsHeader);
	str.append(m_strStatsDispInfo);
	str += std::format(L"\nGraphics card : {}", m_strAdapterDescription);

	const auto Rule = [&](const std::wstring& title, const wchar_t* right) {
		std::wstring line = L"-- " + title + L' ';
		const size_t tail = right ? wcslen(right) + 1 : 0;
		line.append(line.size() + tail + 2 <= kTimeEnd ? kTimeEnd - line.size() - tail : 2, L'-');
		if (right) {
			line += L' ';
			line += right;
		}
		str += L'\n';
		str += line;
	};

	// The pipeline's lines. ms < 0: no time to show. A time is counted in the total, or is the
	// total, or is neither -- a frame made every few seconds, one made for a refresh -- and is then
	// in brackets: every such line said "not in the total" until 3.8.
	//
	// The text gets the room left before the time column, broken between words, and
	// what does not fit goes on the lines under it, under the text: a step that has a lot
	// to say -- "(no Super Resolution: chroma by shaders)" -- once pushed its time out
	// of the column and the box. Lines of its own the text brings ("\n ...", the HDR
	// metadata) follow as they are.
	int step = 0;
	double total = 0;
	bool bTimed = false;
	enum class Time { Counted, Total, Aside };
	const auto Line = [&](const std::wstring& label, const std::wstring& text, double ms, const Time time) {
		std::wstring line = label;
		line.resize(std::max(line.size(), kLabel), L' ');
		line += L": ";
		const size_t indent = line.size();
		const size_t room = kTimeEnd - kTime - 1 - indent;
		const size_t own = text.find(L'\n');
		const std::wstring first = text.substr(0, own);
		std::wstring more;   // the lines the text could not keep on the first
		size_t pos = 0;
		while (pos < first.size()) {
			size_t end = first.size();
			if (end - pos > room) {
				// The last space that leaves the line within the room, or a hard cut
				// for a word longer than the room itself.
				const size_t space = first.rfind(L' ', pos + room);
				end = (space != std::wstring::npos && space > pos) ? space : pos + room;
			}
			std::wstring piece = first.substr(pos, end - pos);
			if (!pos) {
				line += piece;
			} else {
				more += L'\n';
				more.append(indent, L' ');
				more += piece;
			}
			pos = end;
			while (pos < first.size() && first[pos] == L' ') {
				pos++;
			}
		}
		if (ms >= 0) {
			line.append(kTimeEnd - kTime - line.size(), L' ');
			line += time != Time::Aside ? std::format(L"{:6.1f}", ms)
				: std::format(L"{:>6}", ms < 99.95 ? std::format(L"({:.1f})", ms) : std::format(L"({:.0f})", ms));
			if (time == Time::Counted) {
				total += ms;
				bTimed = true;
			}
		}
		str += L'\n';
		str += line;
		str += more;
		if (own != std::wstring::npos) {
			str.append(text, own);
		}
	};
	const auto Step = [&](const wchar_t* name, const std::wstring& text, double ms) {
		Line(std::format(L"{} {}", ++step, name), text, ms, Time::Counted);
	};
	const auto SubStep = [&](const wchar_t* name, const std::wstring& text, double ms) {
		Line(std::format(L"    {}", name), text, ms, Time::Counted);
	};
	const auto Ms = [&](CGpuStageTimes::Stage stage) { return m_DlssStageTimes.MeanMs(stage); };
	// Two stages shown as one figure; negative when neither ran lately.
	const auto Sum = [](double a, double b) { return (a < 0 && b < 0) ? -1.0 : std::max(a, 0.0) + std::max(b, 0.0); };

	// -- What comes in.
	Rule(L"Source", nullptr);
	str.append(m_strStatsInputFmt);
	if (m_Dovi.bValid && m_Dovi.bHasMMR) {
		str.append(L", MMR");
	}
	const wchar_t frametype = (m_SampleFormat != D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE) ? 'i' : 'p';
	str += std::format(L"\nFrame rate    : {:7.3f}{} in, {:7.3f} drawn",
		m_pFilter->m_FrameStats.GetAverageFps(), frametype, m_pFilter->m_DrawStats.GetAverageFps());

	str.append(m_OsdPlus.Text());

	// -- Each step, in the order the picture goes through them.
	Rule(std::format(L"Pipeline, in {}", DXGIFormatToString(m_InternalTexFmt)), L"GPU ms");
	const bool bSubsampled = m_srcParams.Subsampling == 420 || m_srcParams.Subsampling == 422;

	// The artifact removal, on the decoded planes as the sample is copied; asked for
	// and not done, it says why.
	// Its time only while it does something: a logo to hide, or one being looked for. With none
	// yet it read "none yet: Find the logo  0.0", a step that cost nothing and said little.
	if (m_bHideLogo) {
		const bool bWorks = m_bLogoActive && (m_Logo.HasLogo() || m_Logo.Working());
		Step(L"Logo", m_bLogoActive ? m_Logo.Status() : m_strLogoWhyNot, bWorks ? Ms(CGpuStageTimes::Logo) : -1.0);
	}
	if (m_iDeblock != DEBLOCK_Off || m_bDeband) {
		Step(L"Artifacts", m_strCleanStatus, Sum(Sum(Ms(CGpuStageTimes::Deblock), Ms(CGpuStageTimes::Deband)), Ms(CGpuStageTimes::Grain)));
		if (const std::wstring grid = GridText(); !grid.empty()) {
			SubStep(L"block grid", grid, -1);
		}
	}

	// The chroma rebuilt by the shaders and handed to the processor in 4:4:4, as the
	// sample is copied.
	if (m_D3D11VP.IsReady() && m_bChromaReplacedVP && bSubsampled) {
		Step(L"Chroma", std::format(L"{} -> 4:4:4 {}, for the processor",
			m_srcParams.Subsampling == 420 ? L"4:2:0" : L"4:2:2", ChromaScalingName()), Ms(CGpuStageTimes::Prepass));
	}

	// The conversion: the processor converts the picture itself, its chroma included
	// unless the step above took that, and resizes it in the same call when it is the one
	// resizing -- its time is then the resizing's too, and the Scaling step has none of its
	// own. Otherwise the shaders convert, with the Chroma upsampling method, a
	// prescaler's time included.
	const UINT dstW = m_videoRect.Width();
	const UINT dstH = m_videoRect.Height();
	const bool bResized = m_srcRectWidth != dstW || m_srcRectHeight != dstH;
	// The processor resizes on its first turn, or on its second after DLSS 5 NR or the DLAA
	// Picture cleaner before the resizing.
	const bool bVPResizesHere = m_D3D11VP.IsReady() && VPResizesFirst() && !m_bVPScalingUseShaders && !m_bVPScaled;
	if (m_D3D11VP.IsReady()) {
		std::wstring text = std::format(L"D3D11 VP to {}", DXGIFormatToString(m_D3D11OutputFmt));
		if (bSubsampled && !m_bChromaReplacedVP) {
			// Aligned: converted by the processor, from planes moved against where its driver
			// puts them (VPChromaPlace.h).
			// Asked for and not done: interlaced pictures have come, and this driver
			// deinterlaces NV12 alone (ChromaToShaders); or the pass written for this
			// source and method did not compile; or a format it does not take.
			text += !m_bVPReplaceChroma ? (m_VPChromaBack.On() ? L", chroma aligned" : L", converts chroma")
				: InterlacedForReal() ? L", converts chroma (interlaced pictures)"
				: m_bChromaPassFailed ? L", converts chroma (4:4:4 pass failed)"
				: L", converts chroma (not replaced in this format)";
		}
		if (bVPResizesHere && bResized) {
			text += L", resizes";
		}
		if (m_bVPPreEnlarged) {
			text += std::format(L", to {}x{} for RTX Video HDR", m_TexConvertOutput.desc.Width, m_TexConvertOutput.desc.Height);
		}
		// The chroma moved for it as the sample was copied is part of its work: no step of its own.
		Step(L"Processor", text, m_VPChromaBack.On() ? Sum(Ms(CGpuStageTimes::VP), Ms(CGpuStageTimes::Prepass)) : Ms(CGpuStageTimes::VP));
	} else if (m_PSConvColorData.bEnable) {
		std::wstring text = L"shaders";
		if (bSubsampled) {
			text += L", chroma ";
			text += ChromaScalingName();
		}
		Step(L"Convert", text, Ms(CGpuStageTimes::ShaderConvert));
	}

	// The motion, all of it on this one line: measured once on this picture for everything
	// after it that wants it (CMotionStage), with the shape each takes, and its time; and where
	// the pictures made stand on motion of their own -- NVIDIA VFG's, or EchoStorm's on the
	// pair -- that too, measured as they are made and in their time. It was said on the frame
	// generation's line, and under DLSS SR and the DLAA after scaling once more, so that what
	// the chain measured was in three places and VFG's was in none.
	//
	// The motion measured on the pair is timed apart from the picture made from it
	// (CFrameMaker::PairMotionMs), and its time is here. With the frame generation it is measured
	// once a picture of the film, as the stage is, and counted in the total; for a cadence slip,
	// once in a while, and not counted, as the interpolated frame is not. Named only while the frame
	// maker is wanted: a 24 fps film once kept a line for a frame it never needed.
	{
		std::wstring text;
		double ms = -1;        // shown
		double counted = -1;   // of it, in the total
		if (m_MotionStage.IsCreated() && !m_strMotion.empty()) {
			text = m_strMotion;
			ms = counted = Ms(CGpuStageTimes::Motion);
		}
		const bool bFG = FgEvery() > 0;
		bool bAside = false;
		if ((bFG || (CadenceSlips() == CADENCE_SLIPS_OnCutOrMade && CadenceActive())) && m_FrameMaker.Ready()) {
			if (const std::wstring made = m_FrameMaker.MotionText(); !made.empty()) {
				text += text.empty() ? L"" : L"; ";
				text += made;
				if (const double pairMs = bFG || m_FrameMaker.OwnTimesKnown() ? m_FrameMaker.PairMotionMs() : -1.0; pairMs >= 0) {
					if (bFG) {
						ms = counted = Sum(counted, pairMs);
					} else if (ms < 0) {
						ms = pairMs;
						bAside = true;
					} else {
						text += std::format(L" ({:.1f})", pairMs);
					}
				}
			}
		}
		if (!text.empty()) {
			Line(std::format(L"{} Motion", ++step), text, ms, bAside ? Time::Aside : Time::Total);
			if (counted >= 0) {
				total += counted;
				bTimed = true;
			}
		}
	}

	// DLSS 5 NR where it runs: at the source's size before the resizing, or after it.
	// A session that is not running says why, where it would have run.
	const auto DlssNRSteps = [&](bool bAfterUpscale) {
		if (!m_bDlssNR) {
			return;
		}
		if (!m_bDlssNRActive) {
			if (!bAfterUpscale) {
				Step(L"DLSS 5 NR", m_DlssNR.GetStatsLine(), -1);
			}
			return;
		}
		if (bAfterUpscale != m_bDlssNRAfterUpscale) {
			return;
		}
		static const wchar_t* const styles[] = { L"default", L"natural", L"cinematic" };
		const wchar_t* style = (m_DlssParams.iStyle >= 0 && m_DlssParams.iStyle < (int)std::size(styles))
			? styles[m_DlssParams.iStyle] : L"?";
		// Timed on the Direct3D 12 device it runs on, by timestamps on its own queue.
		// The rest of its tuning is on its page: six numbers behind six letters told nobody anything.
		Step(L"DLSS 5 NR", std::format(L"{}, preset {}, intensity {:.2f}{}",
			style, m_DlssParams.iPreset, m_DlssParams.fIntensity, bAfterUpscale ? L", after upscaling" : L""),
			m_DlssNRTimes.Mean());
		const bool bNRAuto = m_iDlssNRWorkingScale == DLSSNR_SCALE_AUTO;
		if (m_DlssCompose.IsCreated()) {
			// The reduction and the composition at a working size below the picture's.
			SubStep(L"working", std::format(L"{} % ({}x{}){}", NRWorkingScale(),
				m_DlssCompose.WorkWidth(), m_DlssCompose.WorkHeight(), bNRAuto ? L", Auto" : L""),
				Sum(Ms(CGpuStageTimes::NRReduce), Ms(CGpuStageTimes::NRCompose)));
		} else if (bNRAuto) {
			SubStep(L"working", m_bDlssRenderAhead ? L"100 %, Auto" : L"100 %, Auto (Render ahead is off)", -1);
		}
		if (m_iDlssNRStabilizer > 0) {
			SubStep(L"stabilizer", !m_DlssStabilizer.IsCreated() ? std::format(L"{} (not started)", m_iDlssNRStabilizer)
				: !m_MotionStage.HasFlow() ? std::format(L"{} (no motion: {})", m_iDlssNRStabilizer, m_MotionStage.GetStatusLine())
				: std::to_wstring(m_iDlssNRStabilizer),
				Ms(CGpuStageTimes::NRStabilize));
		}
	};

	// The DLAA Picture cleaner where it runs, in the order it runs: before the resizing on the
	// film at its own size, or after it at the size the picture is shown at; before DLSS 5 NR
	// on the same side, or after it when asked to. Ticked and not running, the step says why,
	// as DLSS SR's does.
	const auto DlaaStep = [&](bool bAfterUpscale) {
		if (!m_bDlaaAfterScaling || m_bDlssSR || bAfterUpscale != (m_iDlaaPlace != DLAA_PLACE_Before)) {
			return;
		}
		if (m_bDlaaAfterActive && m_bDlaaAfterRan && m_DlssSR.IsFeatureReady()) {
			// Its preset, the last letter of DLSS SR's own line, and the size it runs at.
			const std::wstring sr = m_DlssSR.GetStatsLine();
			const size_t slash = sr.rfind(L'/');
			const Tex2D_t* pOut = m_DlssSR.GetOutput();
			Step(L"DLAA", std::format(L"preset {}, {}x{}", slash == std::wstring::npos ? sr : sr.substr(slash + 1),
				pOut->desc.Width, pOut->desc.Height), Ms(CGpuStageTimes::SR));
			if (!m_strDlssSRMotion.empty()) {
				SubStep(L"motion", m_strDlssSRMotion, -1);
			}
		} else {
			Step(L"DLAA", !DlssSRSupportedHere() ? std::wstring(L"not supported by this GPU")
				: m_DlssSR.IsInitialised() ? std::wstring(L"starting") : m_DlssSR.GetStatsLine(), -1);
		}
	};
	const auto DlssSteps = [&](bool bAfterUpscale) {
		const bool bNRHere = m_bDlssNR && m_bDlssNRAfterUpscale == bAfterUpscale;
		if (!(m_bDlaaAfterNR && bNRHere)) {
			DlaaStep(bAfterUpscale);
		}
		DlssNRSteps(bAfterUpscale);
		if (m_bDlaaAfterNR && bNRHere) {
			DlaaStep(bAfterUpscale);
		}
	};
	DlssSteps(false);

	// The resizing, whoever does it, with all it cost: the resize shader, and before it
	// the processor's second turn, DLSS SR or an mpv prescaler.
	{
		// From the size the shaders receive: the source's, or what the processor left
		// where it enlarged a small picture for RTX Video HDR (the Processor step says so).
		// As the film has it, before it is turned.
		const CSize from = m_bVPPreEnlarged ? VPConvertTexSize() : VPOutputSourceSize();
		const UINT fromW = PictureOnItsSide() ? from.cy : from.cx;
		const UINT fromH = PictureOnItsSide() ? from.cx : from.cy;
		std::wstring text = m_iRotation
			? std::format(L"{}x{} r{}°> {}x{}", fromW, fromH, m_iRotation, dstW, dstH)
			: std::format(L"{}x{} -> {}x{}", fromW, fromH, dstW, dstH);
		// DLSS SR names itself in the shader names, DLAA included, which runs at no change of size.
		// After the downscalers the names are theirs, and DLSS SR follows them on the line.
		const auto IsDlssSR = [](const wchar_t* name) { return name && !wcsncmp(name, L"DLSS SR", 7); };
		const bool bDlssSR = m_bDlssSRActive && m_DlssSR.IsFeatureReady()
			&& (IsDlssSR(m_strShaderX) || IsDlssSR(m_strShaderY) || m_bDlssSRDownscaled);
		double extra = -1;
		if (bResized || bDlssSR) {
			// With DLSS Super Resolution on, the video processor never scales, and the
			// resize after DLSS reads as no scaling at all.
			const bool bSecondTurn = m_bVPScaled;
			if (bVPResizesHere || bSecondTurn) {
				text.append(L" D3D11");
				if (m_srcRectWidth < dstW && m_srcRectHeight < dstH) {
					// The driver is asked for it exactly as upstream asks, and answers
					// that it will; on a 4:4:4 picture it then leaves the picture alone,
					// so the line says which of the two happened rather than starring
					// work nobody did.
					const bool bChromaKept = bSecondTurn ? m_VPScaleKey.bKeepChroma : m_bChromaReplacedVP;
					if (bChromaKept && m_iVPSuperRes != SUPERRES_Disable) {
						text.append(L" (no Super Resolution: chroma by shaders)");
					} else if (bSecondTurn ? m_bVPScaleSuperRes : m_bVPUseSuperRes) {
						text.append(L" SuperResolution*");
					} else if (m_iVPSuperRes != SUPERRES_Disable && !VPSuperResAllowed(bSecondTurn ? 10 : m_srcParams.CDepth)) {
						// Upstream's refusal, which nothing else on the screen explains.
						text.append(L" (no Super Resolution: Windows colour management)");
					}
				}
				// On its first turn the processor resizes in the call that converts, and
				// the Processor step's time is the resizing's too. It writes the picture
				// at its size into a texture of its own, and the resize shader then only
				// copies it to its place in the window -- a film with black bars, or one
				// in a window -- which is the time this step shows: 0.5 ms for a 4K
				// picture, read as Super Resolution's until the line said so.
				if (bSecondTurn) {
					extra = Ms(CGpuStageTimes::VPScale);
				} else if (Ms(CGpuStageTimes::Resize) >= 0) {
					text.append(L", placed by the shaders");
				}
			} else if (bDlssSR) {
				// The Downscaling method first, when it brought the picture to the screen's size.
				if (m_bDlssSRDownscaled) {
					text += L' ';
					if (m_strShaderX) {
						text.append(m_strShaderX);
						if (m_strShaderY && m_strShaderY != m_strShaderX) {
							text += L'/';
							text.append(m_strShaderY);
						}
					} else if (m_strShaderY) {
						text.append(m_strShaderY);
					}
					text += L',';
				}
				// Its quality mode and preset, DLAA among them: the last word of its own line.
				const std::wstring sr = m_DlssSR.GetStatsLine();
				const size_t space = sr.rfind(L' ');
				text += L" DLSS SR ";
				text.append(space == std::wstring::npos ? sr : sr.substr(space + 1));
				extra = Sum(Ms(CGpuStageTimes::SR), Ms(CGpuStageTimes::SRDownscale));
			} else {
				text += L' ';
				if (m_strShaderX) {
					text.append(m_strShaderX);
					if (m_strShaderY && m_strShaderY != m_strShaderX) {
						text += L'/';
						text.append(m_strShaderY);
					}
				} else if (m_strShaderY) {
					text.append(m_strShaderY);
				}
				if (m_bMpvLumaRan) {
					extra = Ms(CGpuStageTimes::MpvLuma);
				}
			}
		} else if (bVPResizesHere && m_bVPUseSuperRes && !m_bChromaReplacedVP) {
			// Nothing to resize, and the driver's Super Resolution runs all the same: upstream
			// asks for it on the turn that resizes whatever the sizes, the level checked
			// against the source alone, and the driver acts on a picture at its own size up
			// to 2560x1440 -- a 1080p film at 1920x1080, the processor's step 13.2 ms against
			// 0.4 without it (playback_test --vpturns), its time in that step. Shrinking it
			// does not (vp444_probe --native), which is why only the same size says so.
			text.append(L" D3D11 SuperResolution*");
		}
		Step(L"Scaling", text, Sum(extra, Ms(CGpuStageTimes::Resize)));
		if (bDlssSR && !m_strDlssSRMotion.empty()) {
			SubStep(L"motion", m_strDlssSRMotion, -1);   // only when it has none: the Motion step says which it has
		} else if (m_bDlssSR && !bDlssSR) {
			// Ticked and not enlarging: why, or that nothing needed enlarging.
			SubStep(L"DLSS SR", m_DlssSR.GetStatsLine(), -1);
		}
	}

	DlssSteps(true);

	// Everything after the resize, at the size the picture is shown at.
	{
		std::wstring text;
		const auto Add = [&](const std::wstring& what) {
			if (!text.empty()) {
				text += L", ";
			}
			text += what;
		};
		if (m_strCorrection) {
			Add(m_strCorrection);
		}
		if (m_pPSHDR10ToneMapping) {
			Add(L"tone mapping");
		}
		if (m_bHdrCurveStep) {
			Add(m_bHdrCurveRan ? L"HDR curve" : L"HDR curve (not on this SDR picture)");
		} else if (m_bHdrTuneStep) {
			Add(L"HDR curve tune, measuring");
		}
		if (m_pPSSharpen) {
			Add(std::format(L"{} {}", m_iSharpen == SHARPEN_UnsharpClamp ? L"Unsharp + Clamp"
				: m_iSharpen == SHARPEN_CAS ? L"AMD CAS" : L"Adaptive-Sharpen",
				m_iSharpenLevel));
		}
		if (m_pPostScaleShaders.size()) {
			Add(std::format(L"{} shader{}", m_pPostScaleShaders.size(), m_pPostScaleShaders.size() > 1 ? L"s" : L""));
		}
		if (GrainIsAStep()) {
			Add(std::format(L"grain {}", m_iCleanGrain));
		}
		if (m_bDitherUsed) {
			Add(L"dither");
		}
		if (!text.empty()) {
			Step(L"Finish", text, Ms(CGpuStageTimes::Finish));
		}
	}

	// Why the pictures made are not those of the generator first asked for, in brackets: each reason a
	// few words the frame maker gives (VfgWhyNot, RifeWhyNot), VFG's and then RIFE's or OccFGv3's.
	const auto WhyNot = [&]() {
		std::wstring why = m_FrameMaker.VfgWhyNot();
		const auto Add = [&why](const std::wstring& more) {
			why += (why.empty() || more.empty() ? L"" : L", ") + more;
		};
		Add(m_FrameMaker.RifeWhyNot());
		if (!m_FrameMaker.MakesVfg() && m_FrameMaker.SteppedOffOwn()) {
			Add(std::format(L"{} too slow", CFrameMaker::NameOf(m_FrameMaker.OwnWanted())));
		}
		return why.empty() ? why : L" (" + why + L")";
	};

	// The cadence slips: every picture copied out and measured for a scene change while a
	// slip may come, and the interpolated frame made for one no scene change came in time
	// for. That one is made every few seconds and not for every picture: its time is
	// its own, timed on the GPU and brought to the GPU's pace of the moment (the median
	// of the last nine), and is not in the total. The motion it stands on, where it was
	// measured on the pair, is on the Motion step; what decides whether one is made is the
	// two together (CFrameMaker::MadeMs). Its size is the picture's, which the Scaling step has.
	const int cadenceSlips = CadenceSlips();
	if (cadenceSlips != CADENCE_SLIPS_Off && (m_PresentSchedule.SlipsPlaced() || Ms(CGpuStageTimes::Cadence) >= 0)) {
		Step(L"Cadence", L"scene change detector", Ms(CGpuStageTimes::Cadence));
		if (cadenceSlips == CADENCE_SLIPS_OnCutOrMade) {
			// VFG with its model, and the one asked for where that is too slow here; OccFGv3 until the
			// model is loaded, and for good where it cannot be or the low one is too slow too; EchoFG
			// where OccFGv3 is as well.
			const bool bVfg = m_FrameMaker.MakesVfg();
			std::wstring text = L"one frame per hiccup";
			if (m_FrameMaker.Failed()) {
				text = L"no frame per hiccup (needs Direct3D 11.1)";
			} else if (bVfg) {
				text += L", " + m_FrameMaker.VfgStatus();
				if (const unsigned missed = m_FrameMaker.VfgMissed()) {
					text += std::format(L", {} failed ({})", missed, m_FrameMaker.VfgError());
				}
			} else {
				text += WhyNot();
			}
			Line(bVfg ? std::wstring(L"    VFG") : std::format(L"    {}", m_FrameMaker.OwnName()), text,
				(bVfg ? m_FrameMaker.TimedCount() > 0 : m_FrameMaker.OwnTimesKnown()) ? m_FrameMaker.HiccupSynthMs() : -1.0, Time::Aside);
		}
	}

	// The frame generation: who makes the pictures and what one costs the GPU (made once for
	// several refreshes, not in the total), the rate held, and what could not be made. EchoFG's
	// is the picture alone: the motion measured on the pair for it is on the Motion step.
	if (const int every = FgEvery(); every > 0) {
		const bool bRife = m_FrameMaker.WantsRife();
		const std::wstring who = m_FrameMaker.MakesVfg() ? L"NVIDIA VFG, " + m_FrameMaker.VfgStatus()
			: (bRife && m_FrameMaker.RifeReady() ? (m_FrameMaker.RifeIsMotion() ? std::format(L"{} + RIFE", m_FrameMaker.OwnName()) : std::wstring(L"RIFE, else EchoFG"))
				: std::wstring(m_FrameMaker.OwnName())) + WhyNot();
		const double hz = m_dRefreshPeriodMs > 0 ? 1000.0 / m_dRefreshPeriodMs : 0.0;
		const ScreenRate::State screen = ScreenRate::Now();
		const int times = FrameGenTimes(m_iFrameGenTarget);
		const double filmFps = 10000000.0 * (m_bDoubleFrames ? 2 : 1) / std::max(m_pFilter->m_FrameStats.GetAverageFrameDuration(), (REFERENCE_TIME)1);
		const std::wstring rate = times ? (FgMadeAPicture(1000.0 / filmFps) < times * 0.98 - 1.0
				? std::format(L"every refresh ({}x is more than {:.0f} Hz)", times, hz)
				: std::format(L"{}x: {:.3f} fps on {:.0f} Hz", times, times * filmFps, hz))
			: screen.target <= 0 ? std::wstring(L"every refresh")
			: screen.bNone ? std::format(L"every refresh (no {} Hz mode)", screen.target)
			: every == 1 ? std::format(L"{} fps", screen.target)
			: std::format(L"{} fps on {:.0f} Hz", screen.target, hz);
		Line(L"  Frame gen", std::format(L"{}, {}", who, rate), m_FrameMaker.TimedCount() ? m_FrameMaker.SynthMs() : -1.0, Time::Aside);
		// Not made: a scene change there, or no time -- found out as it was to be made, or its refresh
		// gone by before it could be asked for.
		Line(L"    pictures", std::format(L"{} made, {} at cuts, {} too late",
			m_PresentSchedule.FramesMade(), m_PresentSchedule.FramesAtCut(), m_PresentSchedule.FramesNotMade() + m_PresentSchedule.FramesLate()),
			-1, Time::Aside);
		// Those VFG failed on, OccFGv3 or EchoFG making them on the spot: counted in the pictures made.
		if (const unsigned missed = m_FrameMaker.MakesVfg() ? m_FrameMaker.VfgMissed() : 0) {
			Line(L"    VFG", std::format(L"{} failed ({}), made by {}", missed, m_FrameMaker.VfgError(), m_FrameMaker.OwnName()), -1, Time::Aside);
		}
		// What RIFE runs on and what one of its pictures takes on its own queue, and of the pictures to
		// make since it started, those it made in time: OccFGv3 without its motion makes the others, or
		// EchoFG.
		if (bRife && m_FrameMaker.RifeReady()) {
			Line(L"    RIFE", std::format(L"{}, {} of {} in time", m_FrameMaker.RifeEngine(), m_FrameMaker.RifeTaken(), m_FrameMaker.RifeFrames()),
				m_FrameMaker.RifeMs(), Time::Aside);
		}
		// The player's own display mode, which the target took the place of.
		if (screen.askedHz > 0) {
			Line(L"    screen", std::format(L"{:.0f} Hz, the player asked for {} Hz", hz, screen.askedHz), -1, Time::Aside);
		}
	} else if (FgStopped() && FgAsked() > 0) {
		Line(L"  Frame gen", std::format(L"off ({} too slow)", m_FrameMaker.OwnName()), -1.0, Time::Aside);
	} else if (const int asked = FgAsked(); asked > 0 && FgNothingBetween(asked)) {
		// Asked for, and no refresh between two pictures: the screen at the film's own rate. Said,
		// since nothing else on the screen does.
		const double filmMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
		Line(L"  Frame gen", std::format(L"nothing to make: {:.3f} fps on {:.3f} Hz", 1000.0 / filmMs, 1000.0 / m_dRefreshPeriodMs), -1.0, Time::Aside);
	} else if (m_iFrameGen != FRAMEGEN_Off && (!m_bDlssRenderAhead || (m_iFrameGen == FRAMEGEN_Vfg && m_FrameMaker.VfgFailed()))) {
		// Asked for, and none: NVIDIA VFG alone, which this PC does not run, or without render ahead.
		Line(L"  Frame gen", std::format(L"off ({})", m_bDlssRenderAhead ? m_FrameMaker.VfgWhyNot() : std::wstring(L"Render ahead is off")), -1.0, Time::Aside);
	}

	// What the steps cost together, against the time a picture lasts: the first thing
	// to look at when pictures come late. With the frame generation, the pictures made in a
	// frame's time as well -- as many as it has refreshes but one, or as the target asks for,
	// each at what one costs now -- which the drawn picture's total left out, and which are most
	// of what the GPU does then: 12.6 ms drawn and 1.5 pictures of 10.8 at 60 Hz read as a GPU with two thirds to spare.
	// The motion EchoFG's pictures stand on is measured once a picture of the film, and is in the
	// drawn picture's part with the Motion step; each made picture is the picture alone.
	const double frameMs = m_pFilter->m_FrameStats.GetAverageFrameDuration() / 10000.0 / (m_bDoubleFrames ? 2 : 1);
	if (bTimed) {
		const double made = FgMadeAPicture(frameMs);
		if (made > 0.0 && m_FrameMaker.TimedCount() > 0) {
			// And what EchoFG analyses of a pair once for all its pictures (CFrameMaker::PreparePair).
			const double madeMs = m_FrameMaker.SynthMs();
			const double pairMs = m_FrameMaker.MakesVfg() ? 0.0 : std::max(m_FrameMaker.PairMs() - std::max(m_FrameMaker.PairMotionMs(), 0.0), 0.0);
			Line(L"  Total", std::format(L"{:.1f} drawn{} + {:.1f} x {:.1f} made, of {:.1f} ms", total,
				pairMs >= 0.05 ? std::format(L" + {:.1f} pair", pairMs) : std::wstring(), made, madeMs, frameMs),
				total + pairMs + made * madeMs, Time::Total);
		} else {
			Line(L"  Total", frameMs > 0 ? std::format(L"of {:.1f} ms a picture", frameMs) : std::wstring(), total, Time::Total);
		}
	}

	// What becomes of HDR is not a pass of its own, so it has no number and no time and
	// comes after the total: passthrough is nothing to compute, RTX Video HDR runs inside
	// the processor and is in its time, and a tone mapping or a conversion to SDR is in
	// Finish.
	if (!m_strStatsHDR.empty()) {
		// The star says the driver took RTX Video HDR on; it then leaves out, without a
		// word, a picture the processor writes in fewer than 640x360 pixels
		// (kRtxHdrMinPixels). Where that is what happens, the line says so.
		std::wstring hdr = m_strStatsHDR;
		if (m_bVPUseRTXVideoHDR && m_D3D11VP.IsReady()) {
			const UINT64 written = VPResizesFirst()
				? (UINT64)m_videoRect.Width() * m_videoRect.Height()
				: (UINT64)m_TexConvertOutput.desc.Width * m_TexConvertOutput.desc.Height;
			const wchar_t* const rtx = L"RTX Video HDR*";
			const size_t at = hdr.find(rtx);
			if (written < kRtxHdrMinPixels && at != std::wstring::npos) {
				hdr.insert(at + wcslen(rtx), L", left out by the driver under 640x360");
			}
		}
		Line(L"  HDR", hdr, -1, Time::Aside);
	}
	// The HDR curve as it is applied: the preset and the strength, the values they come to
	// on this display, and the peak the HDR10 metadata now tells the display. Its time is in
	// Finish.
	if (m_bHdrCurve && (m_bHdrCurveStep || !m_strStatsHDR.empty())) {
		const HdrCurve::Values v = HdrCurve::Applied(m_iHdrCurvePreset, m_HdrCurveValues, m_iHdrDisplayMaxNits, m_iHdrCurveStrength);
		std::wstring text = std::format(L"{} {}%: lift {:+.2f} EV to {} nits, mid grey {}", HdrCurve::PresetName(m_iHdrCurvePreset),
			m_iHdrCurveStrength, v.liftEv100 / 100.0, v.rangeNits, v.midGreyNits);
		if (v.startNits) {
			text += std::format(L", roll-off from {} ({}%)", v.startNits, v.rollOffPercent);
		}
		if (v.capNits) {
			text += std::format(L", cap {}", v.capNits);
		}
		if (!m_bHdrCurveStep) {
			text += L"; changes nothing here";
		} else if (m_uHdrCurveSentCap) {
			text += std::format(L"; metadata says {} nits", m_uHdrCurveSentCap);
		}
		Line(L"  HDR curve", text, -1, Time::Aside);
	}
	// Upstream's Measured method: the brightest of the last picture measured, and the peak
	// the curve was given, smoothed over the window. Read back a picture or two late, never
	// waited for; its cost is in Finish.
	if ((m_bSdrMeasureActive || m_bHdrLocalMeasureActive) && m_fHdrMeasuredPeakNits > 0.0f) {
		// the SDR shader keeps the peak above the display's own, so this is what it used
		const float usedNits = m_bSdrMeasureActive
			? std::clamp(m_fHdrSmoothedPeakNits, static_cast<float>(m_iSDRDisplayNits) + 1.0f, 10000.0f)
			: std::min(m_fHdrSmoothedPeakNits, 10000.0f);
		Line(L"  HDR measured", std::format(L"frame peak {:.0f}, used {:.0f} nits", m_fHdrMeasuredPeakNits, usedNits), -1, Time::Aside);
	}
	// RTX Video is the driver's, applied as the NVIDIA app has it set, and Direct3D says
	// nothing of either: what the app is set to, then what the driver really wrote --
	// the brightest picture's peak, the peak over the window and the mean, beside the
	// peak the display reports. A renderer that tone maps the driver's output to the
	// display's peak changes the picture where the first goes past the last. Only of what the
	// driver is asked for on this picture: a prescaler resizing it and an SDR screen left both
	// lines under a picture neither had touched.
	{
		const bool bSuperRes = m_iVPSuperRes != SUPERRES_Disable && m_D3D11VP.IsReady()
			&& (m_bVPScaled ? m_bVPScaleSuperRes : bVPResizesHere && m_bVPUseSuperRes);
		if (m_VendorId == PCIV_NVIDIA && (bSuperRes || m_bVPUseRTXVideoHDR)) {
			const auto& app = m_NvidiaApp.Get();
			if (const std::wstring set = CNvidiaAppSettings::DescribeSwitches(app, bSuperRes, m_bVPUseRTXVideoHDR); !set.empty()) {
				Line(L"  NVIDIA app", set, -1, Time::Aside);
			}
			if (m_bVPUseRTXVideoHDR) {
				if (const std::wstring hdr = CNvidiaAppSettings::DescribeHdr(app); !hdr.empty()) {
					Line(L"  RTX HDR set", hdr, -1, Time::Aside);
				}
			}
		}
	}
	if (m_bRtxHdrMeasureActive && m_fHdrMeasuredPeakNits > 0.0f) {
		const std::wstring over = m_iSdrPeakWindowMs > 0
			? std::format(L"over {:g} s", m_iSdrPeakWindowMs / 1000.0) : std::wstring(L"smoothed");
		std::wstring text = std::format(L"peak {:.0f}, {} {:.0f}, mean {:.0f} nits",
			m_fHdrMeasuredPeakNits, over, m_fHdrSmoothedPeakNits, m_fHdrMeasuredAvgNits);
		if (m_MaxDisplayLuminance >= 100) {
			text += std::format(L"; display {} nits", m_MaxDisplayLuminance);
		}
		Line(L"  RTX HDR out", text, -1, Time::Aside);
	}

	// -- How the picture reaches the screen, in the order it happens.
	Rule(L"Timing", nullptr);

	// Every picture is scheduled against this clock, so when the pictures stop
	// arriving on time the first thing worth knowing is whose clock it is.
	if (m_pFilter->m_szClockName[0]) {
		str += std::format(L"\nClock         : {}{}", m_pFilter->m_szClockName,
			m_pFilter->m_bClockStalled ? L" (stopped: the stream sets the pace)" : L"");
	}

	// The figures below change with every picture, so each keeps a width of its own:
	// one that went from one digit to two moved everything after it on its line, and the
	// line could not be read while the film played.

	// How early a sample is asked for, and how long a picture then takes from its sample to
	// the GPU being done with it. The pictures the GPU was still finishing when Present was
	// called are no longer counted here: they reach their refresh all the same unless On screen
	// counts them late, and the pacing trace has the moment for each.
	if (m_bScheduled || m_bDlssNRActive || m_bDlssSRActive || m_bDlaaAfterActive || m_MpvLuma.IsLoaded()) {
		if (!m_bDlssRenderAhead) {
			str.append(L"\nRender ahead  : off");
		} else if (m_RenderAhead.MeanLatencyMs() >= 0) {
			str += std::format(L"\nRender ahead  : {:3.0f} ms early, ready in {:5.1f} (max {:5.1f})",
				m_RenderAhead.GetAhead() / 10000.0, m_RenderAhead.MeanLatencyMs(), m_RenderAhead.MaxLatencyMs());
		}
	}

	// The last picture on the render thread: copying the sample, drawing it (DLSS 5 NR's
	// work issued, not waited for), waiting for the moment to present it, and Present itself.
	{
		const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
		const uint64_t wait = std::min(m_presentWaitTicks, m_RenderStats.presentticks);
		str += std::format(L"\nCPU (ms)      : copy {:5.1f}, draw {:5.1f}, wait {:5.1f}, Present {:5.1f}",
			m_RenderStats.copyticks / ticksPerMs, m_RenderStats.paintticks / ticksPerMs,
			wait / ticksPerMs, (m_RenderStats.presentticks - wait) / ticksPerMs);
	}

	str.append(m_strStatsPresent);   // the swap chain, and what times each Present

	// The Sync offset is where the picture was meant to go; On screen, where DXGI saw it go. With
	// the second known, the first says nothing the second does not.
	const bool bDiscardUnscheduled = m_bDlssRenderAhead && m_UsedSwapEffect == DXGI_SWAP_EFFECT_DISCARD && m_pFilter->m_filterState == State_Running;
	const bool bOnScreenKnown = m_bScheduled ? m_PresentSchedule.ShownKnown() : (!bDiscardUnscheduled && m_bOnScreenKnown);
	if (!bOnScreenKnown) {
		str += std::format(L"\nSync offset   : {:+6.1f} ms", m_RenderStats.syncoffset / 10000.0);
	}
	if (m_bScheduled) {
		// The Sync offset above is then the refresh chosen against the picture's time.
		// This line is what DXGI reported of a picture already shown, which is the
		// proof of it, and what the schedule had to do to keep the step.
		if (m_PresentSchedule.ShownKnown()) {
			str += std::format(L"\nOn screen     : {:+6.1f} ms", m_PresentSchedule.ShownOffsetMs());
		} else {
			str += L"\nOn screen     :      ? ms";
		}
		str += std::format(L", repeated {}, dropped {}, late {}",
			m_PresentSchedule.RepeatedCount(), m_PresentSchedule.DroppedCount(), m_PresentSchedule.LateCount());
		// The cadence slips placed, on a line of their own: on the line above they took it
		// out of the box. Each is a refresh more, and the line says how each ended: on a
		// scene change, covered by an interpolated frame, or seen -- the picture before held
		// a refresh more -- with how many of those had an interpolated frame that came too
		// late to be shown. "Elsewhere" read as a place on the screen, and "7 not (6
		// interpolated)" as a picture lost, the one left to be worked out.
		const int cadenceSlips = CadenceSlips();
		// Nothing owed -- 24 fps at 60Hz, 25 at 50Hz, a film at the screen's own rate -- is said too,
		// once the film's rate is known: with no line at all, one looked for what had hidden them.
		if (FgEvery() > 0) {
			// The frame generation's own (CPresentSchedule::ChooseFrames): each taken by the pictures
			// made, none seen.
			if (m_PresentSchedule.FrameSlipsOwed() || m_PresentSchedule.FrameSlips()) {
				str += std::format(L"\nHiccups       : {} interpolated", m_PresentSchedule.FrameSlips());
			}
		} else
		if (cadenceSlips != CADENCE_SLIPS_Off && !m_PresentSchedule.SlipsPlaced()
				&& !m_PresentSchedule.SlipsOnCut() && !m_PresentSchedule.SlipsForced()) {
			// Nothing owed often enough to be watched for (CPresentSchedule::kSlipsOften), nothing
			// copied.
			if (m_pFilter->m_FrameStats.GetFrames() > 2 * CPresentSchedule::kSlipsSure) {
				str += L"\nHiccups       : none at this frame rate";
			}
		} else if (cadenceSlips != CADENCE_SLIPS_Off) {
			// Short enough for three-digit counts, two hours of film, within the box.
			const unsigned forced = m_PresentSchedule.SlipsForced();
			str += std::format(L"\nHiccups       : {} on scene changes", m_PresentSchedule.SlipsOnCut());
			if (cadenceSlips == CADENCE_SLIPS_OnCutOrMade) {
				// A made picture is presented before the drawn one that counts its slip: for that
				// moment the made ones are one ahead.
				const unsigned made = std::min(m_PresentSchedule.MadeShown(), forced);
				const unsigned seen = forced - made;
				str += std::format(L", {} interpolated, {} visible", made, seen);
				if (const unsigned late = std::min(m_PresentSchedule.MadeLateCount(), seen)) {
					str += std::format(L" ({} too late)", late);
				}
			} else {
				str += std::format(L", {} visible", forced);
			}
		}
	} else
	if (bDiscardUnscheduled) {
		// Worth saying, since the remedy is one setting away: the Discard swap effect
		// keeps no account of the refreshes, and without it no refresh can be chosen.
		str += L"\nOn screen     : not scheduled (Swap effect: Discard)";
	} else
	if (m_bOnScreenKnown) {
		str += std::format(L"\nOn screen     : {:+6.1f} ms, queue {}", m_rtOnScreenOffset / 10000.0, m_uPresentQueue);
	}

#if SYNC_OFFSET_EX
	{
		const auto [so_min, so_max] = m_Syncs.MinMax();
		const auto [sod_min, sod_max] = m_SyncDevs.MinMax();
		str += std::format(L", range[{:+3.0f};{:+3.0f}], max change{:+3.0f}/{:+3.0f}",
			so_min / 10000.0f,
			so_max / 10000.0f,
			sod_min / 10000.0f,
			sod_max / 10000.0f);
	}
#endif
#if TEST_TICKS
	str += std::format(L"\n1:{:6.3f}, 2:{:6.3f}, 3:{:6.3f}, 4:{:6.3f}, 5:{:6.3f}, 6:{:6.3f} ms",
		m_RenderStats.t1 * 1000 / GetPreciseTicksPerSecond(),
		m_RenderStats.t2 * 1000 / GetPreciseTicksPerSecond(),
		m_RenderStats.t3 * 1000 / GetPreciseTicksPerSecond(),
		m_RenderStats.t4 * 1000 / GetPreciseTicksPerSecond(),
		m_RenderStats.t5 * 1000 / GetPreciseTicksPerSecond(),
		m_RenderStats.t6 * 1000 / GetPreciseTicksPerSecond());
#endif
	// The Sync offset and On screen lines are read against the time the picture is
	// due. With a picture delay that is not its stamp any more, and where the picture
	// really is against the sound is the sum: the delay asked for, and the refresh it got.
	if (m_rtVideoDelay) {
		const double delayMs = m_rtVideoDelay / 10000.0;
		const double offsetMs = (m_bScheduled && m_PresentSchedule.ShownKnown()) ? m_PresentSchedule.ShownOffsetMs()
			: m_bOnScreenKnown ? m_rtOnScreenOffset / 10000.0 : m_RenderStats.syncoffset / 10000.0;
		str += std::format(L"\nVideo delay   : {:+.0f} ms, the picture {:+6.1f} ms from its own time", delayMs, delayMs + offsetMs);
	}

	// The samples that came in, and those left out undrawn: by the renderer for coming too late, and
	// the second fields of a deinterlaced film's. Since the film last started, as every count above.
	str += std::format(L"\nFrames        : {:5} received, {} skipped, {} failed",
		m_pFilter->m_FrameStats.GetFrames(), m_pFilter->m_DrawStats.m_dropped + m_RenderStats.dropped2, m_RenderStats.failed);
	// A picture whose turn was taken away after it had been given one. Without the
	// way out in WaitForRenderTime this is where the picture stopped for good, so
	// the count is worth showing: it says the freeze was really there and was really
	// caught.
	if (m_pFilter->m_nRenderWaitsBroken) {
		str += std::format(L", turns lost: {}", m_pFilter->m_nRenderWaitsBroken);
	}
	if (m_pFilter->m_nRenderWaitsLate) {
		// The details of the last one on a line of their own, under the text: on the same
		// line they took it out of the box.
		str += std::format(L", turns late: {}\n{:16}(turn {:+} ms, clock {:+} ms, base {:+} ms)",
			m_pFilter->m_nRenderWaitsLate, L"", m_pFilter->m_msLastTurnAhead,
			m_pFilter->m_msClockSinceLastTurn, m_pFilter->m_msBaseSinceLastTurn);
	}

	return str;
}

// A line over the picture for a couple of seconds, under the statistics when they
// are up: which preset a key has just recalled, since nothing else would say.
void CDX11VideoProcessor::DrawNotice(ID3D11Texture2D* pRenderTarget)
{
	if (m_strNotice.empty() || m_windowRect.IsRectEmpty()) {
		return;
	}
	if (GetTickCount64() > m_tickNoticeUntil) {
		m_strNotice.clear();
		return;
	}
	// Half as large again as the statistics, and never less than a thirty-sixth of
	// the window's height: the statistics are sized for a desk, and this is read from
	// a sofa. S_FALSE means the face is already there at that size.
	const SIZE rtSize = m_windowRect.Size();
	const UINT fontH = (UINT)std::max(m_StatsFontH * 3 / 2, (int)rtSize.cy / 36) & ~1u;
	SIZE text = {};
	if (FAILED(m_FontNotice.CreateFontBitmap(L"Consolas", fontH, 0)) || FAILED(m_FontNotice.GetTextExtent(m_strNotice.c_str(), &text))) {
		return;
	}
	ID3D11RenderTargetView* pRenderTargetView = nullptr;
	if (S_OK == m_pDevice->CreateRenderTargetView(pRenderTarget, nullptr, &pRenderTargetView)) {
		const int pad = (int)fontH / 3;
		const int x = m_StatsRect.left;
		const int y = m_bShowStats ? m_StatsRect.bottom + 8 : m_StatsRect.top;
		const RECT box = { x, y, x + text.cx + 2 * pad, y + text.cy + 2 * pad };
		m_NoticeBackground.Set(box, rtSize, D3DCOLOR_ARGB(170, 0, 0, 0));
		m_NoticeBackground.Draw(pRenderTargetView, rtSize);
		// The statistics' white, which is the subtitles' brightness in PQ: full white there is
		// 10 000 nits.
		m_FontNotice.Draw2DText(pRenderTargetView, rtSize, (float)(x + pad), (float)(y + pad), m_dwStatsTextColor, m_strNotice.c_str());
		pRenderTargetView->Release();
	}
}

// The video processor works on an engine of its own, and timestamps written on the 3D
// queue around it saw none of its work: with Super Resolution and RTX Video HDR on a
// 1080p film in a 4K window, its step read 0.0 ms while the picture took 21.6 to be
// ready. Two things put the processor between them. One texel of what it wrote, copied
// on the 3D queue, makes that queue wait for the processor before the timestamp that
// ends the step. And the timestamp that starts it is sent to the GPU before the
// processor is asked for anything (BeginVPForTiming): left in the same submission, it
// was held back with the rest of it until the processor was done, and the step still
// read 0.0. With both it reads 17.4 ms, of 20.8 for the whole picture. Only while the
// statistics are timed; the next pass reads that output anyway and waits for it all the
// same.
void CDX11VideoProcessor::WaitForVPForTiming(ID3D11Texture2D* pOutput)
{
	if (!m_DlssStageTimes.IsRecording() || !pOutput) {
		return;
	}
	D3D11_TEXTURE2D_DESC desc = {};
	pOutput->GetDesc(&desc);
	D3D11_TEXTURE2D_DESC probe = {};
	if (m_pVPTimingProbe) {
		m_pVPTimingProbe->GetDesc(&probe);
	}
	if (!m_pVPTimingProbe || probe.Format != desc.Format) {
		m_pVPTimingProbe.Release();
		probe = { 1, 1, 1, 1, desc.Format, { 1, 0 }, D3D11_USAGE_DEFAULT, 0, 0, 0 };
		if (FAILED(m_pDevice->CreateTexture2D(&probe, nullptr, &m_pVPTimingProbe))) {
			return;
		}
	}
	const D3D11_BOX texel = { 0, 0, 0, 1, 1, 1 };
	m_pDeviceContext->CopySubresourceRegion(m_pVPTimingProbe, 0, 0, 0, 0, pOutput, 0, &texel);
}

// The timestamp that starts the processor's step, sent to the GPU before the processor
// is asked for anything.
void CDX11VideoProcessor::BeginVPForTiming(CGpuStageTimes::Stage stage)
{
	m_DlssStageTimes.Begin(m_pDeviceContext, stage);
	if (m_DlssStageTimes.IsRecording()) {
		m_pDeviceContext->Flush();
	}
}
