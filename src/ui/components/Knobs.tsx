import { Component } from '@geastack/core'
import { pedalboard as store } from '../stores/PedalboardStore'
import './Knobs.css'

// Home on boards with two rotary encoders: the screen is split down the
// middle, and each half names what the knob beneath it turns. A click on the
// left knob pages through the pairs; a click on the right one saves the preset.
export class Knobs extends Component {
  template() {
    return (
      <div>
        <button class="knob-preset" onClick={() => store.show(3)}>
          {store.presetName}
        </button>
        <div class="knob-page">{store.knobStatus || store.knobPage}</div>
        <div class="knob-divider" />
        <div class="knob-half left">
          <span class="knob-block">{store.knobLeftBlock}</span>
          <span class="knob-name">{store.knobLeftName}</span>
          <span class="knob-value">{store.knobLeftValue}</span>
        </div>
        <div class="knob-half right">
          <span class="knob-block">{store.knobRightBlock}</span>
          <span class="knob-name">{store.knobRightName}</span>
          <span class="knob-value">{store.knobRightValue}</span>
        </div>
        <button class="home-pill knob-chain" onClick={() => store.show(0)}>
          Pedal
        </button>
        <button class="home-pill knob-master" onClick={() => store.command(3)}>
          <span class={{ 'status-dot': true, lit: store.engaged }} />
          <span>{store.engaged ? 'On' : 'Off'}</span>
        </button>
      </div>
    )
  }
}
