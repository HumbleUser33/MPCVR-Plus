// --tmotionshare: the motion measured once for everyone (CMotionStage, as the renderer's
// MeasureMotion has it) against what each consumer measured on its own before.
//
// Included by harness.cpp after fggen_suite.inl, whose scenes and readers it uses. The
// renderer measures on the first picture of its chain in RGB, the film's own size, and each
// consumer takes the vectors at its own size; each used to run Optical Flow of its own on
// the picture it worked on. The scenes of --tfgmotion, their truth exact: a 4K film frame, a
// window moving over it by known amounts, an object over a still picture, fine bars. The
// film is 1920x1080, the screen 3840x2160. For each consumer, today's vectors and the
// shared ones against the truth -- the mean endpoint error over the scenes that move, where
// there is detail, along the picture's edges, every field brought to the screen's pixels by
// the same bilinear first -- and, where the two must be the same vectors, how far apart:
//   DLSS SR enlarging the film: the same picture, the same settings, the same vectors.
//   DLSS 5 NR at 100 %: the same, its raw vectors and the cleaned ones the network takes.
//   DLSS 5 NR at 55 %: its flow on the reduced picture, or on the film's at the same
//     coarseness, the vectors drawn at its working size.
//   DLSS 5 NR beside DLSS SR: the flow frame DLSS SR's, its box a pixel wider.
//   The Picture cleaner after the scaling: its flow on the enlarged picture, or on the film's, the
//     vectors drawn at the screen's size.
//   The same turned 90 degrees on the screen: the film's vectors through the stage's view
//     (Place::Of, ps_motion_view.hlsl) against the truth turned with it.
// Shared vectors no worse than today's -- 5 % and 0.02 px of the mean -- pass.
// Then the DLAA's strict vectors drawn a second time beside the camera model's
// (CMotionStage::Work::strictProof), as MeasureMotion has them where DLSS 5 NR takes the camera's
// and the Picture cleaner the strict ones, against a stage measuring for the cleaner alone
// (CDlssStabilizer::ForDlaaCleaner): the same vectors to the bit pass.

namespace temporal {

namespace {

struct ShareCase {
	const char* name;
	int kind;   // 0 SR, 1 NR 100 %, 2 NR 55 %, 3 NR with SR, 4 DLAA after, 5 DLAA after turned
};

const ShareCase kShareCases[] = {
	{ "DLSS SR, 1080 to 4K",              0 },
	{ "DLSS 5 NR at 100 %",               1 },
	{ "DLSS 5 NR at 55 %",                2 },
	{ "DLSS 5 NR beside DLSS SR",         3 },
	{ "Picture cleaner after, 4K",        4 },
	{ "Picture cleaner after, turned 90", 5 },
};

// A B8G8R8A8 picture turned as the renderer draws it at 90 degrees (FillVertices): the
// screen's pixel (x, y) shows the source's (y, h - 1 - x).
std::vector<uint8_t> TurnBgra(const std::vector<uint8_t>& in, int w, int h)
{
	std::vector<uint8_t> out(in.size());
	const int W = h, H = w;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			memcpy(&out[4 * ((size_t)y * W + x)], &in[4 * ((size_t)(h - 1 - x) * w + y)], 4);
		}
	}
	return out;
}

// The frame's truth turned with it: a vector (vx, vy) of the source is (-vy, vx) on the screen.
FgFrame TurnFrame(const FgFrame& f, int w, int h)
{
	FgFrame t;
	const int W = h, H = w;
	t.truthX.resize(f.truthX.size());
	t.truthY.resize(f.truthY.size());
	t.known.resize(f.known.size());
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const size_t s = (size_t)(h - 1 - x) * w + y, d = (size_t)y * W + x;
			t.truthX[d] = -f.truthY[s];
			t.truthY[d] = f.truthX[s];
			t.known[d] = f.known[s];
		}
	}
	return t;
}

struct ShareScore {
	double mean = 0, detail = 0, edge = 0;
	int n = 0;
	void Add(const FgErrors& e)
	{
		mean += FgErrors::Mean(e.all);
		detail += std::max(0.0, FgErrors::Mean(e.detail));
		edge += std::max(0.0, FgErrors::Mean(e.edge));
		n++;
	}
	double Mean() const { return n ? mean / n : -1; }
	double Detail() const { return n ? detail / n : -1; }
	double Edge() const { return n ? edge / n : -1; }
};

} // namespace

static int RunMotionShare(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
	Head("The motion measured once for everyone, against each consumer's own");
	g_report = _wfopen(L"temporal_results_motionshare.txt", L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::string error;
	CStabilizerPasses sp;
	CFgPasses fp;
	bool bReady = factory && sp.Init(dev, error) && fp.Init(dev, error);
	Check(bReady, ("the stabilizer's and the bench's passes" + (bReady ? std::string() : ": " + error)).c_str());
	const int SW = 1920, SH = 1080, DW = 3840, DH = 2160, BW = 4800, BH = 2700;
	std::vector<float> big;
	if (bReady) {
		bReady = LoadPicture(factory, L"upscale_refs\\4K1.png", BW, BH, big, error);
		Check(bReady, ("the picture: " + error).c_str());
	}
	int failures = 0;
	std::map<ID3D11Texture2D*, CComPtr<ID3D11ShaderResourceView>> views;
	const auto View = [&](ID3D11Texture2D* tex) -> ID3D11ShaderResourceView* {
		if (!tex) {
			return nullptr;
		}
		CComPtr<ID3D11ShaderResourceView>& v = views[tex];
		if (!v) {
			dev->CreateShaderResourceView(tex, nullptr, &v);
		}
		return v;
	};
	FgField up;
	bReady = bReady && up.Create(dev, DW, DH, DXGI_FORMAT_R16G16_FLOAT);

	for (const ShareCase& c : kShareCases) {
		if (!bReady) {
			break;
		}
		// Where today's consumer measured, and at what size it takes its vectors.
		const bool bNR = c.kind >= 1 && c.kind <= 3;
		const bool bTurned = c.kind == 5;
		const int cw = c.kind == 2 ? 1056 : (c.kind >= 4 ? (bTurned ? DH : DW) : SW);
		const int ch = c.kind == 2 ? 594 : (c.kind >= 4 ? (bTurned ? DW : DH) : SH);
		// Today: the consumer's own Optical Flow on its own picture; the Picture cleaner's own
		// cleaning, as the filter runs it (CDlssStabilizer::ForDlaaCleaner), either way.
		const bool bCleaner = c.kind >= 4;
		CDlssStabilizer::FlowSettings ownFlow = bNR ? CDlssStabilizer::ForDlssNR(0)
			: bCleaner ? CDlssStabilizer::ForDlaaCleaner() : CDlssStabilizer::ForDlssSR();
		CDlssStabilizer own;
		HRESULT hr = own.Create(dev, ctx, cw, ch, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), !bNR, ownFlow);
		// Shared: the film's picture, at the finest any consumer asks for, as MeasureMotion
		// works it out.
		CMotionStage::FlowSettings flow = bCleaner ? CDlssStabilizer::ForDlaaCleaner() : CDlssStabilizer::ForDlssSR();
		flow.flowBlur = (c.kind == 1 || c.kind == 2) ? 0 : 1;
		const auto Lines = [](double h) { return h / (h >= 1440 ? 4 : (h >= 720 ? 2 : 1)); };
		const double lines = c.kind >= 4 ? Lines(DH) : (c.kind == 2 ? Lines(ch) : Lines(SH));
		double factor = std::clamp(SH / lines, 1.0, 4.0);
		if (std::abs(factor - std::round(factor)) < 1e-4) {
			factor = std::round(factor);
		}
		flow.flowFactor = (float)factor;
		CMotionStage stage;
		if (SUCCEEDED(hr)) {
			hr = stage.Create(dev, ctx, SW, SH, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), flow);
		}
		if (FAILED(hr) || !own.HasFlow() || !stage.HasFlow()) {
			Check(false, std::format("{}: Optical Flow ({})", c.name, (const char*)CW2A(stage.GetStatusLine().c_str())).c_str());
			failures++;
			continue;
		}
		CMotionStage::Output outRaw, outClean;
		outRaw.kind = CMotionStage::Kind::Raw;
		outRaw.width = cw;
		outRaw.height = ch;
		outClean = outRaw;
		outClean.kind = CMotionStage::Kind::Cleaned;
		outClean.bCut = !bNR;
		if (bTurned) {
			const RECT dst = { 0, 0, cw, ch };
			outRaw.place = outClean.place = CMotionStage::Place::Of(SW, SH, dst, dst, cw, ch, 90, false);
		}
		CMotionStage::Work work;
		work.bClean = true;
		work.bCut = !bNR || c.kind == 3;   // beside DLSS SR, the cut is tested for it

		Tex2D_t film[2], mine[2];
		for (int i = 0; i < 2; i++) {
			film[i].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, SW, SH, Tex2D_DefaultShader);
			mine[i].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, cw, ch, Tex2D_DefaultShader);
		}

		// What is compared: the cleaned vectors for DLSS SR, the DLAA and the network; the
		// raw ones the stabilizer warps its history with too.
		const int fields = bNR ? 2 : 1;
		ShareScore todayScore[2], sharedScore[2];
		double maxApart[2] = {};
		bool bRead = true;
		for (const FgScene& s : kFgScenes) {
			own.Reset();
			stage.Reset();
			FgErrors eToday[2], eShared[2];
			FgFrame f;
			for (int t = 0; t < kFgSteps && bRead; t++) {
				MakeFgFrame(big, BW, BH, DW, DH, s, (float)t, f);
				const std::vector<uint8_t> src = HalfBgra(f.bgra, DW, DH);
				std::vector<uint8_t> pic;
				if (c.kind == 0 || c.kind == 1 || c.kind == 3) {
					pic = src;
				} else if (!ScaleBgra(factory, src, SW, SH, cw, ch, pic)) {
					bRead = false;
					break;
				}
				if (bTurned) {
					std::vector<uint8_t> enlarged;
					bRead = ScaleBgra(factory, src, SW, SH, DW, DH, enlarged);
					pic = TurnBgra(enlarged, DW, DH);
				}
				const int cur = t & 1;
				ctx->UpdateSubresource(film[cur].pTexture, 0, nullptr, src.data(), 4 * SW, 0);
				ctx->UpdateSubresource(mine[cur].pTexture, 0, nullptr, pic.data(), 4 * cw, 0);
				own.PrepareMotion(ctx, mine[cur].pShaderResource);
				stage.Measure(ctx, film[cur].pShaderResource, work);
				ID3D11Texture2D* today[2] = { own.GetMotionVectors(), bNR ? own.GetRawMotion() : nullptr };
				ID3D11Texture2D* shared[2] = { stage.Vectors(ctx, 0, outClean), bNR ? stage.Vectors(ctx, 1, outRaw) : nullptr };
				if (t < kFgSettle) {
					continue;
				}
				const FgFrame truth = bTurned ? TurnFrame(f, DW, DH) : FgFrame();
				for (int k = 0; k < fields && bRead; k++) {
					std::vector<float> ax, ay, bx, by;
					bRead = today[k] && shared[k] && ReadField(dev, ctx, today[k], cw, ch, ax, ay) && ReadField(dev, ctx, shared[k], cw, ch, bx, by);
					for (size_t i = 0; bRead && i < ax.size(); i++) {
						maxApart[k] = std::max(maxApart[k], (double)std::hypot(ax[i] - bx[i], ay[i] - by[i]));
					}
					if (!bRead) {
						break;
					}
					if (bTurned) {
						eToday[k].Add(truth, ax, ay);
						eShared[k].Add(truth, bx, by);
						continue;
					}
					// Both to the screen's pixels by the same bilinear, against the 4K truth.
					for (int which = 0; which < 2 && bRead; which++) {
						CFgPasses::Constants cc;
						cc.size[0] = DW;
						cc.size[1] = DH;
						cc.srcSize[0] = cw;
						cc.srcSize[1] = ch;
						fp.Run(ctx, CFgPasses::Upscale, { nullptr, nullptr, View(which ? shared[k] : today[k]) }, up.uav, 0, cc);
						std::vector<float> vx, vy;
						bRead = ReadField(dev, ctx, up.tex, DW, DH, vx, vy);
						if (bRead) {
							(which ? eShared[k] : eToday[k]).Add(f, vx, vy);
						}
					}
				}
			}
			if (s.vx != 0 || s.vy != 0 || s.bObject) {
				for (int k = 0; k < fields; k++) {
					todayScore[k].Add(eToday[k]);
					sharedScore[k].Add(eShared[k]);
				}
			}
		}
		Check(bRead, std::format("{}: the vectors read back", c.name).c_str());
		if (!bRead) {
			failures++;
			continue;
		}
		Out("\n  %s: today on %dx%d, shared on the film's %dx%d (flow factor %.3g, box %u), vectors at %dx%d%s\n",
			c.name, cw, ch, SW, SH, factor, flow.flowBlur, cw, ch, bTurned ? ", turned" : "");
		Out("  %-22s %9s %9s %9s   %9s %9s %9s   %9s\n", "", "today", "detail", "edges", "shared", "detail", "edges", "apart max");
		for (int k = 0; k < fields; k++) {
			Out("  %-22s %9.3f %9.3f %9.3f   %9.3f %9.3f %9.3f   %9.4f\n", k == 0 ? "cleaned vectors" : "raw vectors",
				todayScore[k].Mean(), todayScore[k].Detail(), todayScore[k].Edge(),
				sharedScore[k].Mean(), sharedScore[k].Detail(), sharedScore[k].Edge(), maxApart[k]);
			const bool bSame = c.kind == 0 || c.kind == 1;
			const bool bOk = bSame ? maxApart[k] < 1e-3 : sharedScore[k].Mean() <= todayScore[k].Mean() * 1.05 + 0.02;
			Check(bOk, std::format("{}, {}: {}", c.name, k == 0 ? "cleaned" : "raw",
				bSame ? "the same vectors" : "no worse than today's").c_str());
			failures += bOk ? 0 : 1;
		}
	}

	// The strict vectors of a second PASS 4 against those of a stage that proves every vector.
	if (bReady) {
		CMotionStage::FlowSettings cameraFlow = CDlssStabilizer::ForDlssCamera();
		CMotionStage::FlowSettings strictFlow = CDlssStabilizer::ForDlaaCleaner();
		cameraFlow.flowFactor = strictFlow.flowFactor = 2.0f;   // the film's 1080 lines, about 540
		cameraFlow.flowBlur = strictFlow.flowBlur = 1;
		CMotionStage both, alone;
		HRESULT hr = both.Create(dev, ctx, SW, SH, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), cameraFlow);
		if (SUCCEEDED(hr)) {
			hr = alone.Create(dev, ctx, SW, SH, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), strictFlow);
		}
		const bool bFlow = SUCCEEDED(hr) && both.HasFlow() && alone.HasFlow();
		Check(bFlow, "the strict vectors beside the camera's: Optical Flow");
		failures += bFlow ? 0 : 1;
		Tex2D_t film[2];
		for (int i = 0; bFlow && i < 2; i++) {
			film[i].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, SW, SH, Tex2D_DefaultShader);
		}
		CMotionStage::Output camera, strict, proved;
		camera.kind = CMotionStage::Kind::Cleaned;
		camera.width = SW;
		camera.height = SH;
		camera.bCut = true;
		strict = camera;
		strict.kind = CMotionStage::Kind::Strict;
		proved = strict;
		CMotionStage::Work workBoth, workAlone;
		workBoth.bClean = workAlone.bClean = true;
		workBoth.bCut = workAlone.bCut = true;
		workBoth.strictProof = strictFlow.vectorProof;
		double apart = 0, cameraApart = 0;
		int pictures = 0;
		bool bRead = bFlow;
		for (const FgScene& s : kFgScenes) {
			if (!bRead) {
				break;
			}
			both.Reset();
			alone.Reset();
			FgFrame f;
			for (int t = 0; t < kFgSteps && bRead; t++) {
				MakeFgFrame(big, BW, BH, DW, DH, s, (float)t, f);
				const std::vector<uint8_t> src = HalfBgra(f.bgra, DW, DH);
				const int cur = t & 1;
				ctx->UpdateSubresource(film[cur].pTexture, 0, nullptr, src.data(), 4 * SW, 0);
				both.Measure(ctx, film[cur].pShaderResource, workBoth);
				alone.Measure(ctx, film[cur].pShaderResource, workAlone);
				// The camera model's taken first, as DLSS 5 NR's network takes them before the cleaner.
				ID3D11Texture2D* pCamera = both.Vectors(ctx, 0, camera);
				ID3D11Texture2D* pStrict = both.Vectors(ctx, 1, strict);
				ID3D11Texture2D* pProved = alone.Vectors(ctx, 0, proved);
				std::vector<float> ax, ay, bx, by, cx, cy;
				bRead = pCamera && pStrict && pProved && ReadField(dev, ctx, pStrict, SW, SH, ax, ay)
					&& ReadField(dev, ctx, pProved, SW, SH, bx, by) && ReadField(dev, ctx, pCamera, SW, SH, cx, cy);
				for (size_t i = 0; bRead && i < ax.size(); i++) {
					apart = std::max(apart, (double)std::hypot(ax[i] - bx[i], ay[i] - by[i]));
					cameraApart = std::max(cameraApart, (double)std::hypot(cx[i] - bx[i], cy[i] - by[i]));
				}
				pictures += bRead ? 1 : 0;
			}
		}
		if (bFlow) {
			Check(bRead, "the strict vectors beside the camera's: read back");
			failures += bRead ? 0 : 1;
			Out("\n  The DLAA's strict vectors drawn beside the camera model's, against a stage proving every vector:\n"
				"  %d pictures, %dx%d; apart at most %.6f px (the camera model's from the proved: %.3f px)\n",
				pictures, SW, SH, apart, cameraApart);
			const bool bSame = bRead && apart == 0.0;
			Check(bSame, "the strict vectors beside the camera's: the same to the bit");
			failures += bSame ? 0 : 1;
		}
	}

	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	views.clear();
	factory.Release();   // before COM goes
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return (bReady && !failures) ? 0 : 1;
}

} // namespace temporal
