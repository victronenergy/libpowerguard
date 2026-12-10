# External Limiting

## Context

PowerGuard monitors consumption and production at congestion points in the system.  
The limits are configured statically based on the congestion point fuse/breaker's size.

Another source for limits can be external to PowerGuard.  
An example is a limit sent from the DSO (Distribution System Operator) to the house's control box, forwarded through EEBUS and finally exposed to PowerGuard.

A dynamic external limit could also be exposed from Node-RED.

Multiple external limits can coexist at once, the most restrictive applies.
External limits always apply to the main group in the topology.

Safety is paramount, a failsafe mechanism exists to be resilient to communication issues so the system always remains in a safe state.

## API

**/PowerGuard/ExternalLimit/Name**  
D-Bus type STRING (s)  
Optional

**/PowerGuard/ExternalLimit/Consumption/Active**  
D-Bus type INT32 (i)  
0 \= inactive  
1 \= active  
Anything else \= active

**/PowerGuard/ExternalLimit/Consumption/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Failsafe/Duration**  
D-Bus type INT32 (i)  
Unit: second  
Range: 0 to 2147483646 (0x7FFFFFFE)

**/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Active**  
D-Bus type INT32 (i)  
0 \= inactive  
1 \= active  
Anything else \= active

**/PowerGuard/ExternalLimit/Production/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Failsafe/Duration**  
D-Bus type INT32 (i)  
Unit: second  
Range: 0 to 2147483646 (0x7FFFFFFE)

**/PowerGuard/ExternalLimit/Production/Failsafe/Ac/Power**  
D-Bus type DOUBLE (d)  
Unit: W  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Failsafe/Ac/L1/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Failsafe/Ac/L2/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

**/PowerGuard/ExternalLimit/Production/Failsafe/Ac/L3/Current**  
D-Bus type DOUBLE (d)  
Unit: A  
-1 \= unset

## FAQ

### Should the D-Bus paths be available at all times?

No, but if the limit was active and the service disappears from D-Bus, it will enter failsafe.
If the paths are removed while limiting is active and the service is still on D-Bus, the external limit will be lifted.

### How are removed paths noticed?

D-Bus has no signal for a removed path, so **invalidate the paths before removing them**, `Active` first.  
velib does this by itself; the helpers in this repository do it for veutil, velib_python and aiovelib too.  
PowerGuard treats an invalid `Active` as inactive while the service is still on D-Bus, and lifts the external limit.  
When the service itself disappears, all its values become invalid as well, but then PowerGuard enters failsafe instead.

### Can a subset of the D-Bus be implemented?

Yes, but there is a minimum requirement, every limit value defined must have a corresponding failsafe value.

Example, a power limit requires at minimum the following paths:
- `/PowerGuard/ExternalLimit/Consumption/Active`
- `/PowerGuard/ExternalLimit/Consumption/Ac/Power`
- `/PowerGuard/ExternalLimit/Consumption/Failsafe/Duration`
- `/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/Power`

### Current and/or Power controlled?

They can coexist, the most restrictive limit will be applied.

### When does the failsafe limit trigger?

Failsafe is entered if the service exposing the external limit goes away while the external limit was active.  

In this scenario, PowerGuard will apply the failsafe value for the given failsafe duration if the service does not come back until then.

### How does the failsafe of the external limiting API relate to EEBUS failsafe?

While the values can and will likely be the same, they trigger under different circumstances.

EEBUS failsafe will trigger when the communication between dbus-eebus and the control box is gone.  
When that happens, the PowerGuard external limit advertised by dbus-eebus will update to specify the failsafe value as the main value.

Example:  
Power limit is 10000W.  
Failsafe power limit is 5000W.  

EEBUS normal conditions:  
|Path|Power|
|-----|-----|
|/PowerGuard/ExternalLimit/Consumption/Ac/Power|10000W|
|/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/Power|5000W|

EEBUS communication with control box lost:  
|Path|Power|
|-----|-----|
|/PowerGuard/ExternalLimit/Consumption/Ac/Power|5000W|
|/PowerGuard/ExternalLimit/Consumption/Failsafe/Ac/Power|5000W|

On the other hand PowerGuard failsafe will trigger when the communication between dbus-eebus and venus-powerguard is lost.

### What happens when the failsafe duration expires?

The external limit is lifted, it will go from failsafe value to unlimited.

A duration of 0 is an immediate lift.

## Helper libraries

See [External limiting helpers](README.md#external-limiting-helpers).
