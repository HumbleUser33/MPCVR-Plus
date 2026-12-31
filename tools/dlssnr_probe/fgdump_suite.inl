// --fgdump <pairs.r8> <out.flow>: NVIDIA Optical Flow's raw vectors for many pairs of pictures, for a network
// to learn from (occ_flow\). The pairs are the flow frames themselves, a byte a pixel at --fgdumpsize
// (960x540 unless given: what the filter's stage draws of a 1080p picture), before then now, each pair measured
// from nothing. For each pair, at the engine's own size (a vector for 4 x 4 of them): the vectors now ->
// before, then before -> now, two shorts each in 1/32 of a pixel, then the two costs, a byte each.
//
// --fgrifedump <jobs.bin> <out.motion>: the motion RIFE finds, as OccFGv3 + RIFE is given it (CRifeGenerator, SetMotion),
// by DirectML. The jobs: how many pictures and how many jobs, 32 bits each; the pictures, BGRA, of --fgdumpsize; then
// for each job the picture before, the one after (32 bits, from 0) and t (a float). For each job, what
// cs_rife_unpack.hlsl's MOTION writes: at half the pictures' size, the two flows in their pixels, and under them the
// share of the picture before, four half floats a texel.
//
// Included by harness.cpp after fggen_suite.inl.

namespace temporal {

static int RunFgDump(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& in, const std::wstring& out, UINT W, UINT H, UINT grid, int perf)
{
	CDlssOpticalFlow::Options options;
	options.gridSize = grid;
	options.perfLevel = perf == 0 ? NV_OF_PERF_LEVEL_FAST : perf == 2 ? NV_OF_PERF_LEVEL_SLOW : NV_OF_PERF_LEVEL_MEDIUM;
	CDlssOpticalFlow flow;
	FILE* f = _wfopen(in.c_str(), L"rb");
	FILE* o = _wfopen(out.c_str(), L"wb");
	if (!f || !o || !flow.Init(dev, ctx, W, H, options)) {
		printf("%s\n", f && o ? (const char*)CW2A(flow.GetStatusLine().c_str()) : "a file cannot be opened");
		return 1;
	}
	const size_t bytes = (size_t)W * H;
	std::vector<uint8_t> picture(bytes), got;
	int pairs = 0;
	for (bool ok = true; ok;) {
		flow.Reset();
		for (int p = 0; p < 2 && ok; p++) {
			ok = fread(picture.data(), 1, bytes, f) == bytes;
			if (ok) {
				ctx->UpdateSubresource(flow.FrameTexture(), 0, nullptr, picture.data(), W, 0);
				const bool bMeasured = flow.Execute();
				if (p && !bMeasured) {
					printf("pair %d was not measured: %s\n", pairs, (const char*)CW2A(flow.GetStatusLine().c_str()));
					ok = false;
				}
			}
		}
		if (ok) {
			ok = ReadTexture(dev, ctx, flow.ForwardFlowTexture(), 4, got) && fwrite(got.data(), 1, got.size(), o) == got.size();
			ok = ok && ReadTexture(dev, ctx, flow.BackwardFlowTexture(), 4, got) && fwrite(got.data(), 1, got.size(), o) == got.size();
			for (ID3D11ShaderResourceView* v : { flow.ForwardCost(), flow.BackwardCost() }) {
				CComPtr<ID3D11Resource> r;
				v->GetResource(&r);
				CComQIPtr<ID3D11Texture2D> t(r);
				ok = ok && ReadTexture(dev, ctx, t, 1, got) && fwrite(got.data(), 1, got.size(), o) == got.size();
			}
			pairs += ok ? 1 : 0;
		}
	}
	fclose(f);
	fclose(o);
	printf("%d pairs, %ux%u vectors each\n", pairs, flow.OutputWidth(), flow.OutputHeight());
	return pairs ? 0 : 1;
}

static int RunFgRifeDump(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& in, const std::wstring& out, UINT W, UINT H)
{
	struct Job { int before, after; float t; };
	FILE* f = _wfopen(in.c_str(), L"rb");
	FILE* o = _wfopen(out.c_str(), L"wb");
	int counts[2] = {};
	if (!f || !o || fread(counts, 4, 2, f) != 2 || counts[0] < 2 || counts[1] < 1) {
		printf("the jobs cannot be read\n");
		return 1;
	}
	const size_t bytes = (size_t)W * H * 4;
	std::vector<uint8_t> pictures(bytes * counts[0]), got;
	std::vector<Job> jobs(counts[1]);
	if (fread(pictures.data(), bytes, counts[0], f) != (size_t)counts[0] || fread(jobs.data(), sizeof(Job), jobs.size(), f) != jobs.size()) {
		printf("the jobs end before their time\n");
		return 1;
	}
	fclose(f);
	wchar_t exe[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring dir = exe;
	dir.resize(dir.find_last_of(L'\\'));
	CRifeGenerator rife;
	rife.SetMotion(true);
	if (!rife.Start(dev, W, H, DXGI_FORMAT_B8G8R8A8_UNORM, dir, dir + L"\\models\\rife")) {
		printf("RIFE not started\n");
		return 1;
	}
	for (int i = 0; i < 18000 && rife.GetState() == CRifeGenerator::Loading; i++) {
		Sleep(10);
	}
	std::vector<Tex2D_t> texture(counts[0]);
	bool ok = rife.GetState() == CRifeGenerator::Ready;
	for (int i = 0; i < counts[0] && ok; i++) {
		ok = SUCCEEDED(texture[i].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader));
		if (ok) {
			ctx->UpdateSubresource(texture[i].pTexture, 0, nullptr, pictures.data() + bytes * i, W * 4, 0);
		}
	}
	int done = 0;
	for (const Job& j : jobs) {
		ok = ok && j.before >= 0 && j.before < counts[0] && j.after >= 0 && j.after < counts[0]
			&& rife.SetPair(ctx, texture[j.before].pTexture, j.before + 1, texture[j.after].pTexture, j.after + 1);
		const uint64_t job = ok ? rife.Submit(j.t, 0) : 0;
		ctx->Flush();
		for (int i = 0; job && i < 200000 && !rife.Done(job); i++) {
			i < 100000 ? SwitchToThread() : (Sleep(1), 0);
		}
		Tex2D_t* const made = job && rife.Done(job) ? rife.Output(ctx, job, 0) : nullptr;
		ok = made && ReadTexture(dev, ctx, made->pTexture, 8, got) && fwrite(got.data(), 1, got.size(), o) == got.size();
		if (!ok) {
			break;
		}
		done++;
	}
	fclose(o);
	rife.ReadTimes();
	printf("%d of %d motions, %.2f ms each; %s\n", done, counts[1], rife.MadeMs(), (const char*)CW2A(rife.Status().c_str()));
	return done == counts[1] ? 0 : 1;
}

} // namespace temporal
