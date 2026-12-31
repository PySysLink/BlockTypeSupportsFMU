# BlockTypeSupportsFMU

Plugin of the engine of PySysLink that simulates FMU files, with the versions 1.0, 2.0 and 3.0 of FMI, in Co-Simulation and in Model Exchange. It uses the Modelon FMI Library, that CMake downloads and builds.

It is part of [PySysLink](https://github.com/PySysLink), an open source framework for the simulation of dynamic systems, and it is installed with [PySysLinkBaseBundle](https://github.com/PySysLink/PySysLinkBaseBundle). To use it, see the [installation](https://pysyslink.readthedocs.io/en/latest/installation.html) and the page of the [FMU block](https://pysyslink.readthedocs.io/en/latest/blocks/fmu_library/FMU.html).

This page is for the developers of this repository.

## Low level block

The high level block, in `toolkit_fmu_plugin`, reads the file and shows its variables and its parameters. It is compiled into the low level block `BasicFMU`:

- `FMUInputVariables` and `FMUOutputVariables` are the names of the variables that are connected to the ports.
- The parameters are listed in `FMUParameterNames`, and the value of each one is in `FMUParameter_<name>`.
- An input has direct feedthrough when the FMU declares that one of the used outputs depends on it. If the FMU does not declare the dependencies, all the inputs have direct feedthrough with Model Exchange, and none with Co-Simulation.

## Building and testing

The simplest way is to build all the components together, with [PySysLinkBaseBundle](https://github.com/PySysLink/PySysLinkBaseBundle#building-from-the-sources). To build only this one, PySysLinkBase has to be installed:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
sudo cmake --install build
```

The tests simulate the [Reference FMUs](https://github.com/modelica/Reference-FMUs) in all the versions. CMake downloads and builds them.

## License

[GNU General Public License, version 3](LICENSE), with the [PySysLink Plugin Exception](PLUGIN_EXCEPTION.md): the plugins that
add blocks to PySysLink can have any license, also a proprietary one.
