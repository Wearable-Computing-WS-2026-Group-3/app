import 'dart:ffi';

import 'package:flutter/material.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_platform_widgets/flutter_platform_widgets.dart';
import 'package:open_earable_flutter/open_earable_flutter.dart';
import 'package:open_wearable/apps/posture_tracker/model/earable_attitude_tracker.dart';
import 'package:open_wearable/models/wearable_display_group.dart';
import 'package:open_wearable/view_models/wearables_provider.dart';
import 'package:open_wearable/widgets/devices/devices_page.dart';
import 'package:path/path.dart';
import 'package:provider/provider.dart';

class AcousticAnchorView extends StatefulWidget {
  final EarableAttitudeTracker _tracker;
  final Wearable wearable;

  final String deviceId;

  const AcousticAnchorView(this._tracker, {super.key,
  required this.wearable,
  required this.deviceId});

  @override
  State<AcousticAnchorView> createState() => _AcousticAnchorViewState(wearable: wearable );
}

class _AcousticAnchorViewState extends State<AcousticAnchorView> {
  Wearable wearable;
  WearableDisplayGroup? deviceGroup;

  _AcousticAnchorViewState({
    required this.wearable
  });

  bool manualPosition = false;

  Wearable? partner;

  @override
  void initState() {

  }

  @override
  void dispose() {}

  @override
  Widget build(BuildContext context) {
    WearablesProvider provider = context.read<WearablesProvider>();

    findPartner(wearable, provider).then(_updatePartner);


    return PlatformScaffold(
      appBar: PlatformAppBar(
        title: PlatformText('Acoustic Anchor'),
      ),
      body: ListView(
        children: [
          DeviceRow(
              group: deviceGroup ?? WearableDisplayGroup.single(wearable: wearable),),
          
          Card(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(12, 12, 12, 10),
              child: Column(
                children: [
                  Row(
                    children: [
                      Expanded(
                        child: Text(
                          "Set Position manually"
                        ,),
                        ),
                      PlatformSwitch(
                        value: manualPosition,
                        onChanged: (newValue) {
                          manualPosition = newValue;
                        },
                         ),
                    ],
                  ),
              ],),
            ),
          ),
          Card(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(12, 12, 12, 10),
              child: Expanded(
                child: LayoutBuilder(
                  builder: (context, constraints) {
                    return Align(
                      alignment: Alignment.center,
                      child: SizedBox(
                        width: constraints.maxWidth,
                        child: Expanded(
                          child: _buildPositionView(context),),
                      ),
                      );
                  },
                  ),
              ),
            ),
          ),
        ],
      ),
    );
  }

_updatePartner(Wearable? newPartner) {
  if(newPartner != null) {
    partner = newPartner;
    showPartner(newPartner);
  }
}

Widget _buildPositionView(
  BuildContext context,
) {
  return Image.asset(
    "lib/apps/acoustic_anchor/assets/human_top.png",
    fit: BoxFit.contain,);

}

Future<Wearable?> findPartner(
    Wearable selected,
    WearablesProvider provider,
    ) async {
  final groups = await buildWearableDisplayGroups(
    List<Wearable>.of(provider.wearables),
    shouldCombinePair: (_, __) => false,
  );

  for (final group in groups) {
    if (group.primary.deviceId != selected.deviceId) {
      return group.primary;
    }
  }
  return null;
}

Future<void> showPartner(Wearable partner) async {
  final groups = await buildWearableDisplayGroups(
    [wearable, partner],
    shouldCombinePair: (_, __) => true,
  );

  if (!mounted) return;

  setState(() {
    deviceGroup = groups.firstWhere(
      (group) => group.members.any(
        (device) => device.deviceId == wearable.deviceId,
      ),
    );
  });
}
}
