"""Tests of the toolkit plugin, with the reference FMUs that CMake builds in REFERENCE_FMUS_DIR."""

import os
import shutil
import sys
from pathlib import Path

import pytest

from pysyslink_toolkit.HighLevelBlock import HighLevelBlock
from pysyslink_toolkit.block_libraries.ParseBlockLibraries import (
    load_block_library_plugins_from_paths,
)

PLUGIN_DIRECTORY = Path(__file__).resolve().parents[1] / "toolkit_fmu_plugin"
REFERENCE_FMUS_DIR = Path(os.environ.get("REFERENCE_FMUS_DIR", "missing"))

pytestmark = pytest.mark.skipif(
    not REFERENCE_FMUS_DIR.is_dir(), reason="REFERENCE_FMUS_DIR is not set"
)


@pytest.fixture(scope="module")
def plugin():
    return next(
        plugin
        for plugin in load_block_library_plugins_from_paths([str(PLUGIN_DIRECTORY)])
        if Path(plugin.block_library_plugin_config.yaml_filename).parent == PLUGIN_DIRECTORY
    )


@pytest.fixture
def pslk_path(tmp_path):
    for fmus in REFERENCE_FMUS_DIR.iterdir():
        shutil.copytree(fmus / "fmus", tmp_path / fmus.name)
    path = tmp_path / "system.pslk"
    path.touch()
    return path


def create_block(plugin, pslk_path, model_parameters=None, **values):
    config = plugin.get_block_type_config("fmu_library", "FMU")
    properties = {
        name: {"type": value.type, "value": values.pop(name, value.defaultValue)}
        for name, value in config.configurationValues.items()
    }
    properties.update({name: {"type": "float", "value": value} for name, value in values.items()})
    block = HighLevelBlock.from_dict(
        {
            "id": "block-id", "label": "my block", "inputPorts": 0, "inputPortTypes": [], "outputPorts": 0,
            "outputPortTypes": [], "blockLibrary": "fmu_library", "blockType": "FMU", "properties": properties,
        },
        model_parameters or {},
    )
    render = plugin.get_block_render_information(block, str(pslk_path))
    block.input_ports, block.output_ports = render.input_ports, render.output_ports
    block.input_port_types, block.output_port_types = render.input_port_types, render.output_port_types
    return block, render


def compile_block(plugin, pslk_path, *args, **values):
    block, _ = create_block(plugin, pslk_path, *args, **values)
    return plugin.compile_block(block, str(pslk_path)).blocks[0].to_dict()


@pytest.mark.parametrize("directory", ["fmi1_cs", "fmi1_me", "fmi2", "fmi3"])
def test_parameters_of_the_fmu_are_properties(plugin, pslk_path, directory):
    _, render = create_block(plugin, pslk_path, FMUPath=f"{directory}/BouncingBall.fmu")
    properties = {
        name: value for name, value in render.additional_properties.items() if name.startswith("FMUParameter_")
    }
    assert {name: (value.type, value.defaultValue) for name, value in properties.items()} == {
        "FMUParameter_g": ("float", -9.81), "FMUParameter_e": ("float", 0.7)
    }
    if not directory.startswith("fmi1"):  # Those do not have units
        assert properties["FMUParameter_g"].metadata["unit"] == "m/s2"


def test_compiled_block(plugin, pslk_path):
    block = compile_block(
        plugin, pslk_path, {"K": 2},
        FMUPath="fmi3/Dahlquist.fmu",
        InterfaceType="ModelExchange",
        FMUOutputVariables=["x"],
        FMUParameter_k="K / 4",
    )
    assert block == {
        "Id[string]": "block-id",
        "Name[string]": "FMU my block Low Level",
        "BlockType[string]": "BasicFMU",
        "BlockClass[string]": "BasicBlocksFMU/BasicFMU",
        "InputPortNumber[int]": 0,
        "InputPortTypes[vector<string>]": [],
        "OutputPortNumber[int]": 1,
        "OutputPortTypes[vector<string>]": ["FullySupportedSignalValue.double"],
        "FMUPath[string]": str(pslk_path.parent / "fmi3" / "Dahlquist.fmu"),  # Relative to the system
        "InterfaceType[string]": "ModelExchange",
        "FMUInputVariables[vector<string>]": [],
        "FMUOutputVariables[vector<string>]": ["x"],
        "FMUParameterNames[vector<string>]": ["k"],
        "FMUParameter_k[double]": 0.5,
        "SampleTime[double]": -1.0,
        "ContinuousSampleTimeGroup[int]": 1,
    }


def test_ports_have_the_names_of_the_variables(plugin, pslk_path):
    _, render = create_block(
        plugin, pslk_path, FMUPath="fmi2/Feedthrough.fmu",
        FMUInputVariables=["Float64_continuous_input", "Int32_input"], FMUOutputVariables=["Int32_output"],
    )
    assert render.input_port_labels == ["Float64_continuous_input", "Int32_input"]
    assert render.output_port_labels == ["Int32_output"]


def test_parameters_of_another_fmu_are_ignored(plugin, pslk_path):
    block = compile_block(plugin, pslk_path, FMUPath="fmi2/Dahlquist.fmu", FMUParameter_g=1, FMUParameter_k=3)
    assert block["FMUParameterNames[vector<string>]"] == ["k"]
    assert "FMUParameter_g[double]" not in block


def test_missing_fmu(plugin, pslk_path):
    with pytest.raises(ValueError, match="has no FMUPath"):
        compile_block(plugin, pslk_path)
    with pytest.raises(FileNotFoundError, match="missing.fmu"):
        compile_block(plugin, pslk_path, FMUPath="missing.fmu")


def test_html(plugin, pslk_path):
    def get_html(path):
        return plugin.get_block_html(create_block(plugin, pslk_path, FMUPath=path)[0], str(pslk_path))

    html = get_html("fmi2/BouncingBall.fmu")
    for text in ("Co-Simulation, Model Exchange", "<td>h</td>", "<td>-9.81</td>"):
        assert text in html
    assert "FMU not found" in get_html("missing.fmu")

    (pslk_path.parent / "broken.fmu").write_text("not an FMU")
    assert "Unable to read FMU" in get_html("broken.fmu")


def test_without_fmpy_only_the_blocks_with_an_fmu_fail(plugin, pslk_path, monkeypatch):
    monkeypatch.setitem(sys.modules, "fmpy", None)  # As if it was not installed
    assert load_block_library_plugins_from_paths([str(PLUGIN_DIRECTORY)])
    create_block(plugin, pslk_path)
    with pytest.raises(RuntimeError, match="pip install fmpy"):
        compile_block(plugin, pslk_path, FMUPath="fmi2/BouncingBall.fmu")
