# Mania Style movement

Select **PC Settings > Gameplay > Physics > Mania-style**. The Original option keeps Rush's own movement. Sonic and Blaze share the normal Sonic movement profile in Mania Style; it isn't a replacement for Rush's stages or its authored gimmicks. Changing the option clears pending dash charges and movement bookkeeping without resetting the player's current position or momentum.

- Ordinary dry movement uses Mania's per-tick acceleration, braking, rolling, jump, air-steering and gravity rules. Ground projection and jump takeoff use its signed angle table. At a ledge only the initial vertical tangent is limited, not the rest of the fall. Down by itself starts an ordinary roll once there is enough momentum; holding Left or Right as well keeps the ordinary run.
- Water changes at Rush's actual waterline. Entering water halves the horizontal component and quarters the supported vertical component once, rather than cutting vertical speed to zero. Water uses its own run, roll, steer, jump and gravity settings.
- **Spin Dash:** crouch, tap Jump to start, tap again to rev, then release Down. Both characters use the same charge and decay.
- **Drop Dash:** in an ordinary jump, release Jump, then press and hold it again as the character rises past the variable-height cutoff. Keep holding until landing to roll. Once the ball is fully charged it looks different. Releasing Jump after that but before touchdown cancels the dash.

Stage collision geometry, native launchers, boost, rails, tricks, special stages and drowning remain Rush's. Mania's movement values use 16 fractional bits; the native Rush simulation reports positions and velocities with eight. These are normal Sonic rules, not Mania's separate character abilities, speed shoes or Super forms.
