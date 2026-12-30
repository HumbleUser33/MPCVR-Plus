// --fgdump <pairs.r8> <out.flow>: NVIDIA Optical Flow's raw vectors for many pairs of pictures, for a network
// to learn from (occ_flow\). The pairs are the flow frames themselves, a byte a pixel at --fgdumpsize
// (960x540 unless given: what the filter's stage draws of a 1080p picture), before then now, each pair measured
// from nothing. For each pair, at the engine's own size (a vector for 4 x 4 of them): the vectors now ->
// before, then before -> now, two shorts each in 1/32 of a pixel, then the two costs, a byte each.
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

} // namespace temporal
