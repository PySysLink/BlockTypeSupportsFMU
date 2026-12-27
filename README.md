# BlockTypeSupportsFMU
Block type support for FMU-s, with the FMI versions 1.0, 2.0 and 3.0. It uses the Modelon FMI Library, that CMake downloads
and builds automatically.

## Interface types

The configuration value `InterfaceType` selects how the FMU is simulated:

- `CoSimulation`: the FMU has its own solver, and it is a discrete block with the period `SampleTime` (-1 to inherit it from its
  inputs). The outputs are the ones for the current time. The inputs are held during each step.
- `ModelExchange`: the FMU is a continuous block, and the solver of the simulation integrates its states. State events, time
  events and changes of the discrete inputs are supported. `ActivateEvents` has to be true in the solver to find the exact time
  of the events. `SampleTime` has to be -1.
- `Automatic` (default): Co-Simulation if the FMU has it, and Model Exchange if not.

## Variables

`FMUInputVariables` and `FMUOutputVariables` are the names of the variables that are connected to the ports. The signals are
always doubles. The variables can be real, integer, boolean (0 or 1) or enumeration (the number of the item) scalars. Strings
and FMI 3.0 arrays are not supported.

The high-level FMU block has a property for each parameter of the FMU with a start value. In the low-level block, the parameters
are listed in `FMUParameterNames`, and the value of each one is in `FMUParameter_<name>`.

An input has direct feedthrough when the FMU declares that one of the used outputs depends on it. If the FMU does not declare the
dependencies, all the inputs have direct feedthrough with Model Exchange, and none with Co-Simulation.

## Tests

The tests simulate the [Reference FMUs](https://github.com/modelica/Reference-FMUs) in all the versions. CMake downloads and
builds them.

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```
