// The external interrupt controller of the STM32F446, reference manual RM0390, chapter 10.
//
// Renode's own model for the F4 leaves the pending bit clear after a software trigger, so a handler
// that checks its pending bit, as every handler should, never finds one.

using System.Collections.Generic;
using System.Linq;

using Antmicro.Renode.Core;
using Antmicro.Renode.Core.Structure.Registers;
using Antmicro.Renode.Peripherals.Bus;

namespace Antmicro.Renode.Peripherals.IRQControllers
{
    public class Stm32f446Exti : BasicDoubleWordPeripheral, IKnownSize, IIRQController, INumberedGPIOOutput
    {
        public Stm32f446Exti(IMachine machine) : base(machine)
        {
            Connections = Enumerable.Range(0, Lines).ToDictionary(i => i, i => (IGPIO)new GPIO());

            Define(0x00, "IMR").WithValueField(0, Lines, out mask, name: "MR", changeCallback: (_, __) => Update());
            Define(0x04, "EMR").WithValueField(0, Lines, name: "MR");
            Define(0x08, "RTSR").WithValueField(0, Lines, out rising, name: "TR");
            Define(0x0C, "FTSR").WithValueField(0, Lines, out falling, name: "TR");
            Define(0x10, "SWIER").WithValueField(0, Lines, name: "SWIER", valueProviderCallback: _ => software,
                writeCallback: (_, value) =>
                {
                    // Only a bit that goes from 0 to 1 triggers, and only on a line that is not masked
                    pending |= value & ~software & mask.Value;
                    software |= value;
                    Update();
                });
            Define(0x14, "PR").WithValueField(0, Lines, name: "PR", valueProviderCallback: _ => pending,
                writeCallback: (_, value) =>
                {
                    pending &= ~value;
                    software &= ~value;
                    Update();
                });
        }

        public void OnGPIO(int line, bool value)
        {
            var bit = 1UL << line;
            if(((levels & bit) != 0) == value)
            {
                return;
            }
            levels ^= bit;
            if(((value ? rising.Value : falling.Value) & bit) != 0)
            {
                pending |= bit;
                Update();
            }
        }

        public override void Reset()
        {
            base.Reset();
            pending = 0;
            software = 0;
            Update();
        }

        public long Size => 0x400;

        public IReadOnlyDictionary<int, IGPIO> Connections { get; }

        private DoubleWordRegister Define(long offset, string name)
        {
            var register = new DoubleWordRegister(this);
            RegistersCollection.AddRegister(offset, register);
            return register;
        }

        private void Update()
        {
            foreach(var line in Connections)
            {
                line.Value.Set((pending & mask.Value & (1UL << line.Key)) != 0);
            }
        }

        private ulong pending;
        private ulong software;
        private ulong levels;
        private readonly IValueRegisterField mask;
        private readonly IValueRegisterField rising;
        private readonly IValueRegisterField falling;

        private const int Lines = 23;
    }
}
