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


#pragma once

#include <d3d11_4.h>
#include <atlcomcli.h>
#include <algorithm>
#include "Times.h"
#include "DLSS/DlssTiming.h"

// Whether the GPU is done with everything asked of it up to a moment, and since when.
//
// A fence that raises an event says so as it happens. An event query has to be asked, a
// millisecond and more at a time, and the answer came half a millisecond late on average and one
// and a half at worst -- taken from the time left to make a picture, where the renderer acts on it
// -- for a dozen and more wake-ups a picture. The query stays for what has no fences: Direct3D
// 11.3 and before (Windows 10 1703).
//
// It is ended with the fence too, and asked once when the fence has been reached. The event tells the
// thread and not the driver, which goes on saying "still drawing" of what the GPU has finished until it
// has been asked something: the first Map of a buffer that does not wait then failed 200 times in 200,
// 5 ms after the event as at once, and none did after a query (GeForce RTX 4060, 621.40). The scene
// cut's answer is read once a picture (CStateReadback): no cut was seen, and no hiccup hidden on one.
//
// One of these for each thing waited for: a query ended again while it was still being asked never
// said it was done in time on a 4K film.
class CGpuDone
{
public:
	~CGpuDone() { Release(); }

	void Release()
	{
		m_pFence.Release();
		m_pContext4.Release();
		m_pQuery.Release();
		if (m_hEvent) {
			CloseHandle(m_hEvent);
			m_hEvent = nullptr;
		}
		m_bTried = m_bMarked = false;
		m_value = 0;
		m_tickDone = 0;
	}

	// Everything the context was given so far, sent on its way and to be waited for.
	void Mark(ID3D11Device* pDevice, ID3D11DeviceContext* pContext)
	{
		if (!m_bTried) {
			m_bTried = true;
			CComQIPtr<ID3D11Device5> pDevice5(pDevice);
			m_pContext4 = CComQIPtr<ID3D11DeviceContext4>(pContext);
			if (pDevice5 && m_pContext4 && SUCCEEDED(pDevice5->CreateFence(0, D3D11_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_pFence)))) {
				m_hEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
			}
			if (!m_hEvent) {
				m_pFence.Release();
			}
			const D3D11_QUERY_DESC desc = { D3D11_QUERY_EVENT, 0 };
			pDevice->CreateQuery(&desc, &m_pQuery);
		}
		m_tickDone = 0;
		m_bMarked = false;
		if (m_pQuery) {
			pContext->End(m_pQuery);   // before the fence, which then says it is done as well
			m_bMarked = true;
		}
		if (m_pFence) {
			m_bMarked = SUCCEEDED(m_pContext4->Signal(m_pFence, ++m_value));
		}
		pContext->Flush();   // neither says anything of commands that have not left
		if (m_bMarked && m_pFence) {
			m_bMarked = SUCCEEDED(m_pFence->SetEventOnCompletion(m_value, m_hEvent));
		}
	}

	// When it was seen to be done, without waiting; 0 while it is not, or when nothing can say.
	uint64_t Done(ID3D11DeviceContext* pContext)
	{
		if (!m_bMarked || m_tickDone) {
			return m_tickDone;
		}
		if (m_pFence) {
			const UINT64 reached = m_pFence->GetCompletedValue();
			if (reached == UINT64_MAX) {
				m_bMarked = false;   // the device is gone
			} else if (reached >= m_value) {
				m_tickDone = GetPreciseTick();
				BOOL bDone = FALSE;
				if (m_pQuery) {
					pContext->GetData(m_pQuery, &bDone, sizeof(bDone), D3D11_ASYNC_GETDATA_DONOTFLUSH);   // for the driver to know
				}
			}
		} else {
			BOOL bDone = FALSE;
			const HRESULT hr = pContext->GetData(m_pQuery, &bDone, sizeof(bDone), D3D11_ASYNC_GETDATA_DONOTFLUSH);
			if (hr == S_OK) {
				m_tickDone = GetPreciseTick();
			} else if (FAILED(hr)) {
				m_bMarked = false;
			}
		}
		return m_tickDone;
	}

	// Whether Done may still say so.
	bool Pending() const { return m_bMarked && !m_tickDone; }

	// Sleeps ms at most, and no longer than the GPU takes; kPoll at a time without the fence.
	void Sleep(CPreciseSleep& sleep, const double ms) const
	{
		if (Pending() && m_pFence) {
			sleep.SleepOr(ms, m_hEvent);
		} else {
			sleep.Sleep(Pending() ? std::min(ms, kPollMs) : ms);
		}
	}

	// Waits until it is done, tickLatest at most and while `running` says so; when it was, or 0.
	template <typename Running>
	uint64_t WaitUntil(ID3D11DeviceContext* pContext, CPreciseSleep& sleep, const long long tickLatest, Running&& running)
	{
		const double ticksPerMs = GetPreciseTicksPerSecond() / 1000.0;
		for (;;) {
			if (Done(pContext) || !m_bMarked) {
				break;
			}
			const long long tickNow = (long long)GetPreciseTick();
			if (tickNow >= tickLatest || !running()) {
				break;
			}
			// The film may stop meanwhile: looked at every ten milliseconds.
			Sleep(sleep, std::min((double)(tickLatest - tickNow) / ticksPerMs, 10.0));
		}
		return m_tickDone;
	}

private:
	static constexpr double kPollMs = 1.0;

	CComPtr<ID3D11Fence> m_pFence;
	CComPtr<ID3D11DeviceContext4> m_pContext4;
	CComPtr<ID3D11Query> m_pQuery;
	HANDLE m_hEvent = nullptr;
	UINT64 m_value = 0;
	uint64_t m_tickDone = 0;
	bool m_bTried = false;
	bool m_bMarked = false;
};

// The thread that presents, above the others of its process while it waits for a moment and
// presents, and as it was after: nothing set its priority, and the logo's analysis or a model
// being loaded could have it wait for a turn of the processor at the one moment that counts. No
// more than that stretch, since the thread is the decoder's or the splitter's.
class CPresentPriority
{
public:
	CPresentPriority()
		: m_before(GetThreadPriority(GetCurrentThread()))
	{
		m_bRaised = m_before != THREAD_PRIORITY_ERROR_RETURN && m_before < THREAD_PRIORITY_HIGHEST
			&& SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
	}
	~CPresentPriority()
	{
		if (m_bRaised) {
			SetThreadPriority(GetCurrentThread(), m_before);
		}
	}
	CPresentPriority(const CPresentPriority&) = delete;
	CPresentPriority& operator=(const CPresentPriority&) = delete;

private:
	int m_before;
	bool m_bRaised = false;
};
