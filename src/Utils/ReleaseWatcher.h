#pragma once

#include <atomic>
#include <d3d11.h>
#include <functional>
#include <utility>
#include <winrt/base.h>

namespace cs::util
{
	// D3D private data that calls back when its object is destroyed.
	class ReleaseWatcher final : public ::IUnknown
	{
	public:
		// a_released runs on any thread, possibly inside D3D.
		static bool Attach(ID3D11DeviceChild& a_object, const GUID& a_key, std::function<void()> a_released)
		{
			winrt::com_ptr<::IUnknown> watcher;
			watcher.attach(new ReleaseWatcher(std::move(a_released)));
			return SUCCEEDED(a_object.SetPrivateDataInterface(a_key, watcher.get()));
		}

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID a_iid, void** a_object) override
		{
			if (!a_object)
				return E_POINTER;
			if (a_iid == __uuidof(::IUnknown)) {
				*a_object = static_cast<::IUnknown*>(this);
				AddRef();
				return S_OK;
			}
			*a_object = nullptr;
			return E_NOINTERFACE;
		}

		ULONG STDMETHODCALLTYPE AddRef() override { return ++_references; }

		ULONG STDMETHODCALLTYPE Release() override
		{
			const ULONG remaining = --_references;
			if (remaining == 0) {
				_released();
				delete this;
			}
			return remaining;
		}

	private:
		explicit ReleaseWatcher(std::function<void()> a_released) :
			_released(std::move(a_released)) {}

		std::atomic<ULONG> _references = 1;
		std::function<void()> _released;
	};
}
