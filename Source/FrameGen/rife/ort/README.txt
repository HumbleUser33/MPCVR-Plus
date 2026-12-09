onnxruntime_c_api.h, onnxruntime_ep_c_api.h and dml_provider_factory.h are the C interface
headers of ONNX Runtime 1.24.4 (Microsoft.ML.OnnxRuntime.DirectML, its build\native\include),
copied unchanged. ONNX Runtime is Microsoft's, under the MIT License (LICENSE.txt here).

The filter uses its C interface alone, through the table OrtGetApiBase gives: nothing of ONNX
Runtime is linked in. onnxruntime.dll and DirectML.dll are loaded at run time, by their full
paths, from the RIFE folder beside the filter (Source/FrameGen/rife/RifeGenerator.cpp), and are
not in the filter's own zip.
