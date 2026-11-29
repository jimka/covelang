# Lowering

A lowering has the C23 meaning of the construct (spec 7.4); conversions go to the declared type as written; `auto` only where no conversion is needed.

## Decisions

A lowering must have the C23 meaning of the Cove construct, argued from the standard in spec 7.4: where Cove implies a conversion, the generated C converts to the declared type, printed as written (a typed temporary, a field initializer), so the frontend never needs to understand a type to convert into it. `auto` is only for a value that needs no conversion, such as a call's result struct.
