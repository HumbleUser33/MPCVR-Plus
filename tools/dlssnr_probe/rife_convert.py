"""RIFE's ONNX model made ready for the filter and the bench, from the one vs-mlrt converts.

The models are Practical-RIFE's (hzwer, MIT) as vs-mlrt exports them (AmusementClub/vs-mlrt, its
external-models release, the rife folder): one input of eleven planes, the picture made at the
output, everything in 32-bit floats, and the flow found at RIFE's scale 1. This writes another
model from one of them, with either or both of:

--scale S   RIFE's scale: the flow found on the pictures reduced by S, and the picture still drawn at
            full size. Practical-RIFE gives 0.5 for 4K. Its five blocks look at the picture reduced
            by 16, 8, 4, 2 and 1 at scale 1; at S they look at it reduced by 16/S .. 1/S. The
            factors of the blocks' resizes and of the flow's multiplications are changed, and the
            last block, which at scale 1 has neither, is given them.

--fp16      the weights and the work in half floats, the input and the output too, where the RTX
            cards' tensor cores take them. A coordinate from -1 to 1 in a half float is to 1/2048
            near the edges, half a pixel at 1920 wide; with --flow the warp the picture is made
            with is the caller's, in 32-bit floats.

--flow      the flow and the mask out, in place of the picture: five planes, the flow to the
            picture before (x, y) and to the picture after (x, y) in the network's pixels, and the
            mask before its sigmoid, the share of the picture before. The last warp and the blend,
            which make the picture from them, are left to the caller -- the filter's
            Shaders/d3d12/cs_rife_unpack.hlsl, at the pictures' own size, which can be twice the
            network's.

Whatever is asked, the input's and the output's height and width are named "height" and "width",
for the size to be given as the session is made.

It needs onnx and onnxconverter-common (pip). It reads the model as vs-mlrt's 4.25 and 4.26 are
built, and stops with a message where it finds another.

    python rife_convert.py rife_v4.26.onnx rife_v4.26_fp16_flow.onnx --fp16 --flow    (the filter's)
    python rife_convert.py rife_v4.26.onnx rife_v4.26_fp16.onnx --fp16
    python rife_convert.py rife_v4.26.onnx rife_v4.26_fp16_s05.onnx --fp16 --scale 0.5
"""
import argparse
import sys

import numpy as np
import onnx
from onnx import helper, numpy_helper

BLOCKS = [16.0, 8.0, 4.0, 2.0, 1.0]   # what each block reduces the picture by at scale 1


def fail(message):
    sys.exit("rife_convert: " + message)


class Graph:
    def __init__(self, model):
        self.model = model
        self.g = model.graph
        self.refresh()

    def refresh(self):
        self.producer = {o: n for n in self.g.node for o in n.output}
        self.consumers = {}
        for n in self.g.node:
            for i in n.input:
                self.consumers.setdefault(i, []).append(n)
        self.consts = {i.name: numpy_helper.to_array(i) for i in self.g.initializer}
        for n in self.g.node:
            if n.op_type == "Constant":
                for a in n.attribute:
                    if a.name == "value":
                        self.consts[n.output[0]] = numpy_helper.to_array(a.t)

    def node(self, name):
        found = [n for n in self.g.node if n.name == name]
        if len(found) != 1:
            fail(f"no node {name} (is it vs-mlrt's RIFE 4.25 or 4.26?)")
        return found[0]

    def set_input_const(self, n, index, value):
        """Give input `index` of node n a constant of its own, of the old one's type and shape."""
        old = self.consts.get(n.input[index])
        if old is None:
            fail(f"{n.name}: input {index} is not a constant")
        name = f"{n.name}_input{index}_rescaled"
        self.g.initializer.append(numpy_helper.from_array(np.asarray(value, dtype=old.dtype).reshape(old.shape), name))
        n.input[index] = name
        self.consts[name] = np.asarray(value, dtype=old.dtype).reshape(old.shape)

    def scalar_input(self, n):
        """The index of node n's constant scalar input, and its value."""
        for k, i in enumerate(n.input):
            c = self.consts.get(i)
            if c is not None and c.size == 1:
                return k, float(c.ravel()[0])
        fail(f"{n.name}: no constant scalar input")

    def insert_after(self, after, new_node):
        nodes = list(self.g.node)
        at = nodes.index(after) + 1
        self.g.node.insert(at, new_node)

    def rewire(self, old_output, new_output, keep):
        """Every consumer of old_output but the node named `keep` reads new_output instead (the
        graph holds copies of the nodes inserted, so they are known by name)."""
        for c in self.consumers.get(old_output, []):
            if c.name == keep:
                continue
            for k, i in enumerate(c.input):
                if i == old_output:
                    c.input[k] = new_output


def check(actual, expected, what):
    if not np.allclose(actual, expected):
        fail(f"{what}: {actual} where {expected} was expected (is it vs-mlrt's RIFE 4.25 or 4.26?)")


def rescale(model, scale):
    gr = Graph(model)
    resize_attrs = None
    for i, b in enumerate(BLOCKS[:4]):
        down = gr.node(f"/block{i}/Resize")
        up = gr.node(f"/block{i}/Resize_1")
        mul = gr.node(f"/block{i}/Mul")
        check(gr.consts[down.input[2]], [1, 1, 1 / b, 1 / b], down.name)
        check(gr.consts[up.input[2]], [1, 1, b, b], up.name)
        k, v = gr.scalar_input(mul)
        check(v, b, mul.name)
        gr.set_input_const(down, 2, [1, 1, scale / b, scale / b])
        gr.set_input_const(up, 2, [1, 1, b / scale, b / scale])
        gr.set_input_const(mul, k, b / scale)
        resize_attrs = down.attribute
        if i > 0:
            # the flow so far, given to the block at its size: the Mul by 1 / b among the inputs of
            # the Concat its resize reads
            concat = gr.producer[down.input[0]]
            muls = [gr.producer[x] for x in concat.input if x in gr.producer and gr.producer[x].op_type == "Mul"]
            if len(muls) != 1:
                fail(f"{concat.name}: not one flow multiplied")
            k, v = gr.scalar_input(muls[0])
            check(v, 1 / b, muls[0].name)
            gr.set_input_const(muls[0], k, scale / b)

    # The last block, at 1 at scale 1, has no resize and no multiplication: it is given them.
    conv = [n for n in gr.g.node if n.name.startswith("/block4/") and n.op_type == "Conv"][0]
    concat = gr.producer[conv.input[0]]
    if concat.op_type != "Concat":
        fail(f"{conv.name} does not read a Concat")
    flows = [x for x in concat.input if x in gr.producer and gr.producer[x].op_type == "Add"]
    if len(flows) != 1:
        fail(f"{concat.name}: not one flow")
    flow = flows[0]

    # the flow given to the block, at its size: times S
    gr.g.initializer.append(numpy_helper.from_array(np.asarray(scale, dtype=np.float32), "/block4/flow_in_scale"))
    mul_in = helper.make_node("Mul", [flow, "/block4/flow_in_scale"], ["/block4/flow_in_output_0"], name="/block4/flow_in")
    gr.insert_after(gr.producer[flow], mul_in)
    for k, x in enumerate(concat.input):
        if x == flow:
            concat.input[k] = "/block4/flow_in_output_0"
    gr.refresh()

    # what the block reads, reduced by S
    gr.g.initializer.append(numpy_helper.from_array(np.asarray([1, 1, scale, scale], dtype=np.float32), "/block4/down_scales"))
    down = helper.make_node("Resize", [concat.output[0], "", "/block4/down_scales"], ["/block4/Resize_output_0"], name="/block4/Resize")
    down.attribute.extend(resize_attrs)
    gr.insert_after(concat, down)
    gr.refresh()
    gr.rewire(concat.output[0], "/block4/Resize_output_0", keep=down.name)
    gr.refresh()

    # what it finds, carried back to full size, and its flow times 1 / S
    d2s = [n for n in gr.g.node if n.name.startswith("/block4/") and n.op_type == "DepthToSpace"][0]
    split = gr.node("/block4/Split")
    if split.input[0] != d2s.output[0]:
        fail(f"{split.name} does not read {d2s.name}")
    gr.g.initializer.append(numpy_helper.from_array(np.asarray([1, 1, 1 / scale, 1 / scale], dtype=np.float32), "/block4/up_scales"))
    up = helper.make_node("Resize", [d2s.output[0], "", "/block4/up_scales"], ["/block4/Resize_1_output_0"], name="/block4/Resize_1")
    up.attribute.extend(resize_attrs)
    gr.insert_after(d2s, up)
    split.input[0] = "/block4/Resize_1_output_0"
    gr.refresh()
    gr.g.initializer.append(numpy_helper.from_array(np.asarray(1 / scale, dtype=np.float32), "/block4/flow_out_scale"))
    mul_out = helper.make_node("Mul", [split.output[0], "/block4/flow_out_scale"], ["/block4/Mul_output_0"], name="/block4/Mul")
    gr.insert_after(split, mul_out)
    gr.refresh()
    gr.rewire(split.output[0], "/block4/Mul_output_0", keep=mul_out.name)
    return model


def grid_chains(gr):
    """Each warp's grid as RIFE 4.25 and 4.26 make it: Transpose(Add(base, Mul(Reshape(flow), step))),
    base and step two outputs of the input's Split. The Add, the Mul and the Reshape of each."""
    split = gr.node("/Split")
    chains = []
    for gs in [n for n in gr.g.node if n.op_type == "GridSample"]:
        transpose = gr.producer[gs.input[1]]
        add = gr.producer[transpose.input[0]]
        muls = [gr.producer[x] for x in add.input if x in gr.producer and gr.producer[x].op_type == "Mul"]
        if transpose.op_type != "Transpose" or add.op_type != "Add" or len(muls) != 1:
            fail(f"{gs.name}: its grid is not made as RIFE 4.25 and 4.26 make it")
        mul = muls[0]
        reshapes = [gr.producer[x] for x in mul.input if x in gr.producer and gr.producer[x].op_type == "Reshape"]
        base = [x for x in add.input if x in split.output]
        step = [x for x in mul.input if x in split.output]
        if len(reshapes) != 1 or len(base) != 1 or len(step) != 1:
            fail(f"{gs.name}: its grid does not come from the input's planes and the flow")
        chains.append((add, mul, reshapes[0]))
    if len(chains) != 5:
        fail(f"{len(chains)} warps where five were expected")
    return split, chains


def flow_out(model):
    """The model's end cut off: its output the flow and the mask that end makes the picture with,
    Add(Mul(warped before, Sigmoid(mask)), Mul(warped after, 1 - Sigmoid(mask))), the two warped by
    the last GridSample, on the input's first six planes, with the flow's grid."""
    gr = Graph(model)
    _, chains = grid_chains(gr)
    out = model.graph.output[0].name
    blend = gr.producer.get(out)
    muls = [gr.producer.get(x) for x in blend.input] if blend is not None and blend.op_type == "Add" else []
    if len(muls) != 2 or any(m is None or m.op_type != "Mul" for m in muls):
        fail("the output is not the blend of two pictures")
    sigmoid = warped = None
    for m in muls:
        for x in m.input:
            p = gr.producer.get(x)
            if p is not None and p.op_type == "Sigmoid":
                sigmoid = p
            elif p is not None and p.op_type == "Split":
                warped = p
    last = gr.producer.get(warped.input[0]) if warped is not None else None
    if sigmoid is None or last is None or last.op_type != "GridSample":
        fail("the output is not two warped pictures blended by a mask")
    pictures = gr.producer.get(last.input[0])
    if pictures is None or pictures.op_type != "Reshape" or pictures.input[0] != gr.node("/Split").output[0]:
        fail("the last warp is not of the input's two pictures")
    check(gr.consts[pictures.input[1]], [2, 3, 0, 0], "the last warp's pictures")
    flow = None
    for add, _, reshape in chains:
        if gr.producer[last.input[1]].input[0] == add.output[0]:
            check(gr.consts[reshape.input[1]], [2, 2, 0, 0], "the last warp's flow")
            flow = reshape.input[0]
    if flow is None:
        fail("the last warp's flow not found")
    blend.output[0] = out + "_picture"
    model.graph.node.append(helper.make_node("Concat", [flow, sigmoid.input[0]], [out], name="/flow_and_mask", axis=1))
    # What made the picture alone goes.
    needed, wanted = set(), {out}
    for n in reversed(list(model.graph.node)):
        if any(o in wanted for o in n.output):
            needed.add(id(n))
            wanted.update(n.input)
    kept = [n for n in model.graph.node if id(n) in needed]
    del model.graph.node[:]
    model.graph.node.extend(kept)
    used = {i for n in kept for i in n.input}
    inits = [i for i in model.graph.initializer if i.name in used]
    del model.graph.initializer[:]
    model.graph.initializer.extend(inits)
    del model.graph.value_info[:]
    dims = model.graph.output[0].type.tensor_type.shape.dim
    dims[1].Clear()
    dims[1].dim_value = 5
    return model


def to_fp16(model):
    from onnxconverter_common import float16
    model = float16.convert_float_to_float16(model, keep_io_types=False)
    # The types the converter writes for the tensors in between: with them DirectML would not make
    # the session ("Exception during initialization ... 80070057"); ONNX Runtime finds them itself.
    del model.graph.value_info[:]
    return model


def name_dims(model):
    """The input's and the output's height and width named, where vs-mlrt leaves them free with no
    name: DirectML builds the whole graph as one only for sizes known as the session is made, which
    ONNX Runtime is told by name (AddFreeDimensionOverrideByName)."""
    for io in list(model.graph.input) + list(model.graph.output):
        dims = io.type.tensor_type.shape.dim
        if len(dims) != 4:
            fail(f"{io.name}: {len(dims)} dimensions where four were expected")
        for d, name in ((dims[2], "height"), (dims[3], "width")):
            if d.HasField("dim_value") and d.dim_value > 0:
                fail(f"{io.name}: its {name} is fixed at {d.dim_value}")
            d.dim_param = name


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("source")
    ap.add_argument("target")
    ap.add_argument("--scale", type=float, default=1.0)
    ap.add_argument("--fp16", action="store_true")
    ap.add_argument("--flow", action="store_true")
    a = ap.parse_args()
    model = onnx.load(a.source)
    if a.scale != 1.0:
        if not 0.1 <= a.scale <= 1.0:
            fail("the scale is from 0.1 to 1")
        model = rescale(model, a.scale)
    if a.flow:
        model = flow_out(model)
    if a.fp16:
        model = to_fp16(model)
    name_dims(model)
    onnx.checker.check_model(model, full_check=True)
    onnx.save(model, a.target)
    ins = [(i.name, onnx.TensorProto.DataType.Name(i.type.tensor_type.elem_type)) for i in model.graph.input]
    outs = [(o.name, onnx.TensorProto.DataType.Name(o.type.tensor_type.elem_type),
             [d.dim_value or d.dim_param for d in o.type.tensor_type.shape.dim]) for o in model.graph.output]
    print(f"{a.target}: scale {a.scale}, {'fp16' if a.fp16 else 'fp32'}{', flow' if a.flow else ''}, "
          f"{len(model.graph.node)} nodes, input {ins}, output {outs}")


if __name__ == "__main__":
    main()
