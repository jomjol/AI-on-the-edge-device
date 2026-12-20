# Parameter `HoldNegativeRates`

Default Value: `false`

When enabled together with `AllowNegativeRates = false`, a readout below the last valid value is
treated as a transient recognition error. The last valid value is published again with zero change
and rate instead of returning an empty value with a `Neg. Rate` error.

The unmodified recognition remains available as the raw value in the data log, so image and ROI
problems can still be diagnosed.

This is useful for physical meters that cannot count backwards and whose analog pointers can be
ambiguous during a digit transition.

If you edit the config file manually, prefix this parameter with `<NUMBER>` followed by a dot, for
example:

```ini
main.AllowNegativeRates = false
main.HoldNegativeRates = true
```
