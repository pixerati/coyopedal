import { Component, type GeaElement } from '@geastack/core'
import { pedalboard as store } from '../stores/PedalboardStore'
import './Stage.css'

// The stage UI for boards with two knobs and a stomp switch. Native owns the
// state (src/native/ui/stage_ui.h); these screens only show it and forward
// taps. Every touch target is at least a fingertip wide: the glass is 33 mm
// across, so the screen is cut into a few large zones rather than many
// small controls.

class Half extends Component<GeaElement, { side: number }> {
  template({ side }: { side: number }) {
    const right = side === 1
    return (
      <div class="stage-half-body">
        <span class="stage-block" style={{ color: store.blockColor }}>
          {store.effectPage && (
            <span
              class="stage-light"
              style={{
                borderColor: store.blockColor,
                backgroundColor: store.effectOn ? store.blockColor : '#000000',
              }}
            />
          )}
          <span>{right ? store.rightBlock : store.leftBlock}</span>
          {store.effectPage && (right ? store.rightBlock : store.leftBlock) && (
            <span class="stage-onoff">{store.effectOn ? 'ON' : 'OFF'}</span>
          )}
        </span>
        <span class={`stage-name ${store.effectPage && !store.effectOn ? 'dim' : ''}`}>
          {right ? store.rightName : store.leftName}
        </span>
        <span class={`stage-value ${store.effectPage && !store.effectOn ? 'dim' : ''}`}>
          {right ? store.rightValue : store.leftValue}
        </span>
      </div>
    )
  }
}

// Screen 12. Top band: the song (or preset); tap for the list. Halves: what
// each knob turns; on an effect page a tap switches the effect. Status line:
// tap for the page picker.
export class Play extends Component {
  template() {
    return (
      <div>
        <button class="stage-top" onClick={() => store.command(22)}>
          {store.stageCount && <span class="stage-count">{store.stageCount}</span>}
          {store.engaged ? (
            <span class={`stage-title ${store.stageCount ? '' : 'alone'}`}>{store.stageTitle}</span>
          ) : (
            <span class={`stage-title bypass ${store.stageCount ? '' : 'alone'}`}>BYPASS</span>
          )}
          <span class="stage-subtitle">{store.stageSubtitle}</span>
        </button>
        {store.edited && <span class="stage-edited" />}
        {store.effectPage ? (
          <button class="stage-half left tap" onClick={() => store.command(21, 0)}>
            <Half side={0} />
          </button>
        ) : (
          <div class="stage-half left">
            <Half side={0} />
          </div>
        )}
        {!store.effectPage && <div class="stage-divider" />}
        {store.effectPage ? (
          <button class="stage-half right tap" onClick={() => store.command(21, 1)}>
            <Half side={1} />
          </button>
        ) : (
          <div class="stage-half right">
            <Half side={1} />
          </div>
        )}
        {store.veil && <div class="stage-veil" />}
        <button class="stage-status" onClick={() => store.command(23)}>
          {store.message ? (
            <span class="stage-message">{store.message}</span>
          ) : (
            <span class="stage-status-left">{store.statusLeft}</span>
          )}
          {!store.message && <span class="stage-status-right">{store.statusRight}</span>}
        </button>
        {store.saveProgress > 0 && (
          <div class="stage-save">
            <div class="stage-save-track">
              <div class="stage-save-fill" style={{ width: `${store.saveProgress}%` }} />
            </div>
            <span class="stage-save-label">Hold to save</span>
          </div>
        )}
      </div>
    )
  }
}

class ListRow extends Component<GeaElement, { row: number }> {
  template({ row }: { row: number }) {
    return (
      <button
        class={`stage-row ${row === store.listSelected ? 'selected' : ''}`}
        onClick={() => store.command(24, row)}
      >
        <span class="stage-row-title">{store.listTitles[row]}</span>
        <span class="stage-row-subtitle">{store.listSubtitles[row]}</span>
      </button>
    )
  }
}

// Screen 13: the page picker, the setlist or the presets. Three rows; either
// knob scrolls and the left click picks, or tap a row.
export class StageList extends Component {
  template() {
    return (
      <div>
        <button class="stage-back" onClick={() => store.back()}>
          <span class="chevron">{'‹'}</span>
          <span>{store.listTitle}</span>
        </button>
        <div class="stage-rows">
          {store.listRows > 0 && <ListRow row={0} />}
          {store.listRows > 1 && <ListRow row={1} />}
          {store.listRows > 2 && <ListRow row={2} />}
        </div>
        {store.listPaged && (
          <button class="stage-page up" onClick={() => store.command(25, 0, -1)}>
            {'‹'}
          </button>
        )}
        <span class="stage-footer">{store.listFooter}</span>
        {store.listPaged && (
          <button class="stage-page down" onClick={() => store.command(25, 0, 1)}>
            {'›'}
          </button>
        )}
      </div>
    )
  }
}

class SetupRow extends Component<GeaElement, { row: number; label: string }> {
  template({ row, label }: { row: number; label: string }) {
    return (
      <button
        class={`stage-setup-row ${row === store.setupCursor ? 'selected' : ''}`}
        onClick={() => (row === 3 ? store.enterMaintenance(false) : store.command(27, row))}
      >
        <span>{label}</span>
        <span class="stage-setup-value">{store.setupValues[row]}</span>
      </button>
    )
  }
}

// Screen 15, the last row of the page picker.
export class StageSetup extends Component {
  template() {
    return (
      <div>
        <button class="stage-back" onClick={() => store.back()}>
          <span class="chevron">{'‹'}</span>
          <span>Setup</span>
          <span class="stage-battery">{store.battery}</span>
        </button>
        <div class="stage-rows">
          <SetupRow row={0} label="Stomp" />
          <SetupRow row={1} label="Setlist" />
          <SetupRow row={2} label="Reverb out" />
          <SetupRow row={3} label="Wi-Fi portal" />
        </div>
      </div>
    )
  }
}
