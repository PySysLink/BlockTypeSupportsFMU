#ifndef BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI3_H
#define BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI3_H

#include <fmilib.h>

#include <cmath>

#include "FMUInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    class FMUInstanceFmi3 : public FMUInstance
    {
    private:
        fmi3_import_t* fmu = nullptr;
        const std::string instanceName;
        bool isLibraryLoaded = false;

        static void Logger(fmi3_instance_environment_t instanceEnvironment, fmi3_status_t status, fmi3_string_t, fmi3_string_t message)
        {
            LogMessage(status, static_cast<const FMUInstanceFmi3*>(instanceEnvironment)->instanceName, message ? message : "");
        }

        static bool IsArray(fmi3_import_variable_t* variable)
        {
            auto* dimensions = fmi3_import_get_variable_dimension_list(variable);
            return dimensions != nullptr && fmi3_import_get_dimension_list_size(dimensions) > 0;
        }

        static bool IsNumeric(fmi3_import_variable_t* variable)
        {
            switch (fmi3_import_get_variable_base_type(variable))
            {
                case fmi3_base_type_binary:
                case fmi3_base_type_clock:
                case fmi3_base_type_str:
                    return false;
                default:
                    return !IsArray(variable);
            }
        }

        static double GetStartValue(fmi3_import_variable_t* variable)
        {
            if (!fmi3_import_get_variable_has_start(variable))
            {
                return 0.0;
            }
            switch (fmi3_import_get_variable_base_type(variable))
            {
                case fmi3_base_type_float64: return fmi3_import_get_float64_variable_start(fmi3_import_get_variable_as_float64(variable));
                case fmi3_base_type_float32: return fmi3_import_get_float32_variable_start(fmi3_import_get_variable_as_float32(variable));
                case fmi3_base_type_int64: return static_cast<double>(fmi3_import_get_int64_variable_start(fmi3_import_get_variable_as_int64(variable)));
                case fmi3_base_type_int32: return fmi3_import_get_int32_variable_start(fmi3_import_get_variable_as_int32(variable));
                case fmi3_base_type_int16: return fmi3_import_get_int16_variable_start(fmi3_import_get_variable_as_int16(variable));
                case fmi3_base_type_int8: return fmi3_import_get_int8_variable_start(fmi3_import_get_variable_as_int8(variable));
                case fmi3_base_type_uint64: return static_cast<double>(fmi3_import_get_uint64_variable_start(fmi3_import_get_variable_as_uint64(variable)));
                case fmi3_base_type_uint32: return fmi3_import_get_uint32_variable_start(fmi3_import_get_variable_as_uint32(variable));
                case fmi3_base_type_uint16: return fmi3_import_get_uint16_variable_start(fmi3_import_get_variable_as_uint16(variable));
                case fmi3_base_type_uint8: return fmi3_import_get_uint8_variable_start(fmi3_import_get_variable_as_uint8(variable));
                case fmi3_base_type_bool: return fmi3_import_get_boolean_variable_start(fmi3_import_get_variable_as_boolean(variable)) ? 1.0 : 0.0;
                case fmi3_base_type_enum: return static_cast<double>(fmi3_import_get_enum_variable_start(fmi3_import_get_variable_as_enum(variable)));
                default: return 0.0;
            }
        }

        static FMUCausality GetCausality(fmi3_import_variable_t* variable)
        {
            switch (fmi3_import_get_variable_causality(variable))
            {
                case fmi3_causality_enu_parameter: return FMUCausality::Parameter;
                case fmi3_causality_enu_input: return FMUCausality::Input;
                case fmi3_causality_enu_output: return FMUCausality::Output;
                default: return FMUCausality::Other;
            }
        }

        static std::size_t CountScalars(fmi3_import_variable_list_t* variableList, const std::string& description)
        {
            const std::size_t count = fmi3_import_get_variable_list_size(variableList);
            bool hasArrays = false;
            for (std::size_t i = 0; i < count; i++)
            {
                hasArrays = hasArrays || IsArray(fmi3_import_get_variable(variableList, i));
            }
            fmi3_import_free_variable_list(variableList);
            if (hasArrays)
            {
                throw std::runtime_error("The FMU has " + description + " that are arrays, which is not supported");
            }
            return count;
        }

        void ReadVariables()
        {
            auto* variableList = fmi3_import_get_variable_list(this->fmu, 0);
            for (std::size_t i = 0; i < fmi3_import_get_variable_list_size(variableList); i++)
            {
                auto* variable = fmi3_import_get_variable(variableList, i);
                FMUVariable description;
                description.name = fmi3_import_get_variable_name(variable);
                description.valueReference = fmi3_import_get_variable_vr(variable);
                description.baseType = fmi3_import_get_variable_base_type(variable);
                description.causality = GetCausality(variable);
                description.isNumeric = IsNumeric(variable);
                description.isContinuous = fmi3_import_get_variable_variability(variable) == fmi3_variability_enu_continuous;
                description.startValue = description.isNumeric ? GetStartValue(variable) : 0.0;
                this->variables.emplace(description.name, description);
            }
            fmi3_import_free_variable_list(variableList);

            auto* outputList = fmi3_import_get_outputs_list(this->fmu);
            for (std::size_t i = 0; i < fmi3_import_get_variable_list_size(outputList); i++)
            {
                auto* variable = fmi3_import_get_variable(outputList, i);
                std::size_t dependencyNumber = 0;
                int dependsOnAll = 0;
                std::size_t* dependencies = nullptr;
                char* dependencyKinds = nullptr;
                if (fmi3_import_get_output_dependencies(this->fmu, variable, &dependencyNumber, &dependsOnAll, &dependencies, &dependencyKinds) != 0 || dependsOnAll)
                {
                    continue; // Not declared
                }
                auto& output = this->variables.at(fmi3_import_get_variable_name(variable));
                output.areDirectInputsKnown = true;
                output.directInputs = this->GetInputNames([&](const FMUVariable& input) {
                    return std::find(dependencies, dependencies + dependencyNumber, input.valueReference) != dependencies + dependencyNumber;
                });
            }
            fmi3_import_free_variable_list(outputList);
        }

        template <typename T, typename Function>
        double GetTyped(Function function, const FMUVariable& variable)
        {
            const fmi3_value_reference_t valueReference = variable.valueReference;
            T value{};
            this->CheckStatus(function(this->fmu, &valueReference, 1, &value, 1), "get the variable " + variable.name);
            return static_cast<double>(value);
        }

        template <typename T, typename Function>
        void SetTyped(Function function, const FMUVariable& variable, T value)
        {
            const fmi3_value_reference_t valueReference = variable.valueReference;
            this->CheckStatus(function(this->fmu, &valueReference, 1, &value, 1), "set the variable " + variable.name);
        }

        void Release()
        {
            if (this->isInstantiated)
            {
                if (this->isInitialized && !this->hasFailed)
                {
                    fmi3_import_terminate(this->fmu);
                }
                fmi3_import_free_instance(this->fmu);
            }
            if (this->isLibraryLoaded)
            {
                fmi3_import_destroy_dllfmu(this->fmu);
            }
            fmi3_import_free(this->fmu);
        }

    protected:
        double GetRawValue(const FMUVariable& variable) override
        {
            switch (variable.baseType)
            {
                case fmi3_base_type_float64: return this->GetTyped<fmi3_float64_t>(fmi3_import_get_float64, variable);
                case fmi3_base_type_float32: return this->GetTyped<fmi3_float32_t>(fmi3_import_get_float32, variable);
                case fmi3_base_type_int32: return this->GetTyped<fmi3_int32_t>(fmi3_import_get_int32, variable);
                case fmi3_base_type_int16: return this->GetTyped<fmi3_int16_t>(fmi3_import_get_int16, variable);
                case fmi3_base_type_int8: return this->GetTyped<fmi3_int8_t>(fmi3_import_get_int8, variable);
                case fmi3_base_type_uint64: return this->GetTyped<fmi3_uint64_t>(fmi3_import_get_uint64, variable);
                case fmi3_base_type_uint32: return this->GetTyped<fmi3_uint32_t>(fmi3_import_get_uint32, variable);
                case fmi3_base_type_uint16: return this->GetTyped<fmi3_uint16_t>(fmi3_import_get_uint16, variable);
                case fmi3_base_type_uint8: return this->GetTyped<fmi3_uint8_t>(fmi3_import_get_uint8, variable);
                case fmi3_base_type_bool: return this->GetTyped<fmi3_boolean_t>(fmi3_import_get_boolean, variable);
                default: return this->GetTyped<fmi3_int64_t>(fmi3_import_get_int64, variable); // The enumerations too
            }
        }

        void SetRawValue(const FMUVariable& variable, double value) override
        {
            switch (variable.baseType)
            {
                case fmi3_base_type_float64: this->SetTyped<fmi3_float64_t>(fmi3_import_set_float64, variable, value); break;
                case fmi3_base_type_float32: this->SetTyped<fmi3_float32_t>(fmi3_import_set_float32, variable, static_cast<fmi3_float32_t>(value)); break;
                case fmi3_base_type_int32: this->SetTyped<fmi3_int32_t>(fmi3_import_set_int32, variable, static_cast<fmi3_int32_t>(std::llround(value))); break;
                case fmi3_base_type_int16: this->SetTyped<fmi3_int16_t>(fmi3_import_set_int16, variable, static_cast<fmi3_int16_t>(std::llround(value))); break;
                case fmi3_base_type_int8: this->SetTyped<fmi3_int8_t>(fmi3_import_set_int8, variable, static_cast<fmi3_int8_t>(std::llround(value))); break;
                case fmi3_base_type_uint64: this->SetTyped<fmi3_uint64_t>(fmi3_import_set_uint64, variable, static_cast<fmi3_uint64_t>(std::llround(value))); break;
                case fmi3_base_type_uint32: this->SetTyped<fmi3_uint32_t>(fmi3_import_set_uint32, variable, static_cast<fmi3_uint32_t>(std::llround(value))); break;
                case fmi3_base_type_uint16: this->SetTyped<fmi3_uint16_t>(fmi3_import_set_uint16, variable, static_cast<fmi3_uint16_t>(std::llround(value))); break;
                case fmi3_base_type_uint8: this->SetTyped<fmi3_uint8_t>(fmi3_import_set_uint8, variable, static_cast<fmi3_uint8_t>(std::llround(value))); break;
                case fmi3_base_type_bool: this->SetTyped<fmi3_boolean_t>(fmi3_import_set_boolean, variable, value != 0.0); break;
                default: this->SetTyped<fmi3_int64_t>(fmi3_import_set_int64, variable, static_cast<fmi3_int64_t>(std::llround(value))); break;
            }
        }

    public:
        static std::vector<FMUInterfaceType> GetInterfaceTypes(fmi_import_context_t* context, const std::string& unpackedPath)
        {
            auto* description = fmi3_import_parse_xml(context, unpackedPath.c_str(), nullptr);
            if (description == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            const auto kind = fmi3_import_get_fmu_kind(description);
            fmi3_import_free(description);
            std::vector<FMUInterfaceType> interfaceTypes;
            if (kind & fmi3_fmu_kind_cs)
            {
                interfaceTypes.push_back(FMUInterfaceType::CoSimulation);
            }
            if (kind & fmi3_fmu_kind_me)
            {
                interfaceTypes.push_back(FMUInterfaceType::ModelExchange);
            }
            return interfaceTypes;
        }

        FMUInstanceFmi3(fmi_import_context_t* context, const std::string& unpackedPath, const std::string& instanceName, FMUInterfaceType interfaceType)
            : FMUInstance(interfaceType), instanceName(instanceName)
        {
            this->fmu = fmi3_import_parse_xml(context, unpackedPath.c_str(), nullptr);
            if (this->fmu == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            try
            {
                this->ReadVariables();

                const bool isCoSimulation = interfaceType == FMUInterfaceType::CoSimulation;
                if (!isCoSimulation)
                {
                    this->continuousStateNumber = CountScalars(fmi3_import_get_continuous_state_derivatives_list(this->fmu), "continuous states");
                    this->eventIndicatorNumber = CountScalars(fmi3_import_get_event_indicators_list(this->fmu), "event indicators");
                }

                if (fmi3_import_create_dllfmu(this->fmu, isCoSimulation ? fmi3_fmu_kind_cs : fmi3_fmu_kind_me, this, Logger) != jm_status_success)
                {
                    throw std::runtime_error("Could not load the library of the FMU");
                }
                this->isLibraryLoaded = true;

                // Without a path, the library gives the resources of the unpacked FMU. Without event mode, the FMU handles its
                // events inside of the steps.
                const auto status = isCoSimulation
                    ? fmi3_import_instantiate_co_simulation(this->fmu, instanceName.c_str(), nullptr, fmi3_false, fmi3_false, fmi3_false, fmi3_false, nullptr, 0, nullptr)
                    : fmi3_import_instantiate_model_exchange(this->fmu, instanceName.c_str(), nullptr, fmi3_false, fmi3_false);
                if (status != jm_status_success)
                {
                    throw std::runtime_error("Could not instantiate the FMU");
                }
                this->isInstantiated = true;
            }
            catch (...)
            {
                this->Release();
                throw;
            }
        }

        ~FMUInstanceFmi3() override
        {
            this->Release();
        }

        void Initialize(double startTime, const std::vector<std::pair<FMUVariable, double>>& startValues) override
        {
            this->CheckStatus(fmi3_import_enter_initialization_mode(this->fmu, fmi3_false, 0.0, startTime, fmi3_false, 0.0), "enter the initialization mode");
            for (const auto& [variable, value] : startValues)
            {
                this->SetValue(variable, value);
            }
            this->CheckStatus(fmi3_import_exit_initialization_mode(this->fmu), "exit the initialization mode");
            this->isInitialized = true;
        }

        bool DoStep(double currentTime, double stepSize) override
        {
            fmi3_boolean_t eventHandlingNeeded = fmi3_false;
            fmi3_boolean_t terminateSimulation = fmi3_false;
            fmi3_boolean_t earlyReturn = fmi3_false;
            fmi3_float64_t lastSuccessfulTime = currentTime;
            this->CheckStatus(fmi3_import_do_step(this->fmu, currentTime, stepSize, fmi3_true, &eventHandlingNeeded, &terminateSimulation, &earlyReturn, &lastSuccessfulTime), "do a step");
            return terminateSimulation;
        }

        void SetTime(double time) override
        {
            this->CheckStatus(fmi3_import_set_time(this->fmu, time), "set the time");
        }

        std::vector<double> GetContinuousStates() override
        {
            std::vector<double> states(this->continuousStateNumber);
            this->CheckStatus(fmi3_import_get_continuous_states(this->fmu, states.data(), states.size()), "get the continuous states");
            return states;
        }

        void SetContinuousStates(const std::vector<double>& states) override
        {
            this->CheckStatus(fmi3_import_set_continuous_states(this->fmu, states.data(), states.size()), "set the continuous states");
        }

        std::vector<double> GetDerivatives() override
        {
            std::vector<double> derivatives(this->continuousStateNumber);
            this->CheckStatus(fmi3_import_get_derivatives(this->fmu, derivatives.data(), derivatives.size()), "get the derivatives");
            return derivatives;
        }

        std::vector<double> GetEventIndicators() override
        {
            std::vector<double> indicators(this->eventIndicatorNumber);
            this->CheckStatus(fmi3_import_get_event_indicators(this->fmu, indicators.data(), indicators.size()), "get the event indicators");
            return indicators;
        }

        void CompletedIntegratorStep(bool& isEventNeeded, bool& isTerminateRequested) override
        {
            fmi3_boolean_t enterEventMode = fmi3_false;
            fmi3_boolean_t terminateSimulation = fmi3_false;
            this->CheckStatus(fmi3_import_completed_integrator_step(this->fmu, fmi3_true, &enterEventMode, &terminateSimulation), "complete the integrator step");
            isEventNeeded = enterEventMode;
            isTerminateRequested = terminateSimulation;
        }

        void EnterEventMode() override
        {
            this->CheckStatus(fmi3_import_enter_event_mode(this->fmu), "enter the event mode");
        }

        FMUEventInfo UpdateDiscreteStates() override
        {
            fmi3_boolean_t discreteStatesNeedUpdate = fmi3_false;
            fmi3_boolean_t terminateSimulation = fmi3_false;
            fmi3_boolean_t nominalsChanged = fmi3_false;
            fmi3_boolean_t statesChanged = fmi3_false;
            fmi3_boolean_t nextEventTimeDefined = fmi3_false;
            fmi3_float64_t nextEventTime = 0.0;
            this->CheckStatus(fmi3_import_update_discrete_states(this->fmu, &discreteStatesNeedUpdate, &terminateSimulation, &nominalsChanged, &statesChanged, &nextEventTimeDefined, &nextEventTime), "update the discrete states");
            FMUEventInfo result;
            result.isUpdateNeeded = discreteStatesNeedUpdate;
            result.isTerminateRequested = terminateSimulation;
            if (nextEventTimeDefined)
            {
                result.nextEventTime = nextEventTime;
            }
            return result;
        }

        void EnterContinuousTimeMode() override
        {
            this->CheckStatus(fmi3_import_enter_continuous_time_mode(this->fmu), "enter the continuous time mode");
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI3_H */
